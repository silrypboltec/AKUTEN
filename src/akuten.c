/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * How it works: walk() goes through the lines of a file from top to bottom. It follows !:?, !:@ and !:>, and collects
 * definitions. Values stay as they were written, and expand() replaces the references in them once somebody asks. So
 * a value can use what is defined further down, but conditions, loops and calls only see what is above them.
 */
#define _GNU_SOURCE /* environ, strcasecmp, locale_t */
#define _DARWIN_C_SOURCE
#include "akuten.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#include <xlocale.h>
#define environ (*_NSGetEnviron())
#else
extern char **environ;
#endif

#define LENGTH(array) (sizeof(array) / sizeof *(array))
#define MAX_REFERENCES 8		  /* inside of each other */
#define MAX_NESTING 200			  /* of calls, loops, conditions and included files */
#define MAX_PARENTHESES 64		  /* and unread statements inside of each other */
#define MAX_MADE (64 << 20)		  /* bytes that loops, calls and references may produce */
#define MAX_OUTPUT (1 << 20)	  /* bytes that a function may print */
#define DEFAULT_TIMEOUT 10
#define NOT_RUN "⟨not run⟩"

enum { VAR, LIST, FUNCTION, MAP, BLOCK, TEMPLATE };			/* TEMPLATE: !:( name(parameters) */
enum { ENTRIES = 1, LINES, TEXT };							/* formats of blocks */
enum { KEEP = 1, /* functions do not run, and references to them become !:=name=:! */
	   ENVIRONMENT = 2 /* a $name that is not defined is a variable of the environment */ };

typedef struct {
	char *s;
	int line;
	size_t start, end; /* in the text of the document, end is after the line break */
} Line;

typedef struct {
	Line *at;
	size_t count, room;
} Lines;

typedef struct {
	const char **at;
	size_t count, room;
} Strings;

/* A name that a loop or call gives to a value */
typedef struct Scope {
	const char *name, *value;
	const struct Scope *outer;
} Scope;

typedef struct Item {
	int type;
	const char *name;
	const char *value; /* as written. FUNCTION, and BLOCK of the format TEXT: the lines */
	const char *file;
	int line;
	const char *kind; /* FUNCTION and BLOCK: the word after ":" */
	Lines lines;	  /* BLOCK and TEMPLATE */
	Strings parameters;
	const Scope *scope;
	const char *output; /* FUNCTION: NULL if it failed */
	unsigned ran;		/* changes of the document when it ran */
	bool replaced;
	struct Item *chain; /* an older one with the same hash */
} Item;

typedef struct {
	Item **at;
	size_t count, room;
} Items;

typedef struct {
	const char *file;
	int line;
	const char *text;
} Error;

/* What render shows instead of a part of the text: its pieces */
typedef struct {
	size_t start, end;
} Span;

typedef struct {
	size_t span;
	const char *text; /* to show as it is, or the value of name to be expanded */
	const char *name; /* alone: a reference */
} Piece;

typedef struct {
	const char *name;
	const char *type;
	bool is_list, required, has_min, has_max;
	double min, max;
	const AkutenValue *fallback;
} Option;

typedef struct {
	const char *name;
	int format;
} Kind;

typedef struct Chunk {
	struct Chunk *next;
	size_t used, size;
	max_align_t data[];
} Chunk;

/* A document. All of its memory is in chunks, and is freed at once. */
struct Akuten {
	Chunk *chunks;
	const char *file;
	const char *text;
	size_t length;
	bool run;
	double timeout;
	Akuten *schema;

	Items items;
	Item *table[1024];
	unsigned changes;
	struct { Error *at; size_t count, room; } errors;
	struct { Span *at; size_t count, room; } spans;
	struct { Piece *at; size_t count, room; } pieces;
	struct { Option *at; size_t count, room; } options; /* of a schema */
	struct { Kind *at; size_t count, room; } kinds;		/* of a schema */

	const char *why;  /* the last mistake that a function returned NULL for */
	size_t made;	  /* bytes, see MAX_MADE */
	bool full;		  /* more than that, so reading stopped */
	bool rendering;
	bool needs_run;
	AkutenValue *root;
};

/* Where walk() is */
typedef struct {
	Akuten *d;
	const char *file;
	const struct Files *files; /* being read */
	int line;				   /* of the outermost call, or 0 */
	const char *in;			   /* the function that was called */
	const Scope *scope;
	Lines *out;	 /* inside of a block: gets its lines */
	bool shown;	 /* part of what render shows */
	bool made;	 /* the lines come out of a loop, condition or call, so they are not in the text as they are */
	int depth;
} Context;

typedef struct Files {
	const char *path;
	const struct Files *outer;
} Files;

typedef struct Stack {
	const char *name;
	const struct Stack *outer;
	int depth;
} Stack;

/* Memory and text */

static void *get(Akuten *d, size_t size) {
	size = (size + sizeof(max_align_t) - 1) / sizeof(max_align_t) * sizeof(max_align_t);
	if (!d->chunks || d->chunks->size - d->chunks->used < size) {
		size_t room = size > 65536 / 4 ? size : 65536;
		Chunk *chunk = malloc(sizeof(Chunk) + room);
		if (!chunk)
			abort();
		*chunk = (Chunk){.next = d->chunks, .size = room};
		d->chunks = chunk;
	}
	void *out = (char *)d->chunks->data + d->chunks->used;
	d->chunks->used += size;
	return memset(out, 0, size);
}

static void *grow(Akuten *d, void *old, size_t count, size_t *room, size_t size) {
	if (count < *room)
		return old;
	*room = *room ? *room * 2 : 8;
	void *out = get(d, *room * size);
	if (count)
		memcpy(out, old, count * size);
	return out;
}

#define PUSH(d, array, ...)                                                                                            \
	((array)->at = grow((d), (array)->at, (array)->count, &(array)->room, sizeof *(array)->at),                        \
	 (array)->at[(array)->count++] = __VA_ARGS__)

typedef struct {
	Akuten *d;
	char *s;
	size_t length, room;
} Buffer;

static void put(Buffer *b, const char *s, size_t length) {
	if (b->length + length + 1 > b->room) {
		size_t room = (b->length + length + 1) * 2;
		char *grown = get(b->d, room);
		if (b->length)
			memcpy(grown, b->s, b->length);
		b->s = grown;
		b->room = room;
	}
	if (length)
		memcpy(b->s + b->length, s, length);
	b->length += length;
	b->s[b->length] = '\0';
}

static void puts_to(Buffer *b, const char *s) { put(b, s, strlen(s)); }

static Buffer buffer(Akuten *d) {
	Buffer b = {.d = d};
	put(&b, "", 0);
	return b;
}

static char *copy(Akuten *d, const char *s, size_t length) {
	char *out = get(d, length + 1);
	memcpy(out, s, length);
	return out;
}

static const char *vformat(Akuten *d, const char *format, va_list ap) {
	va_list again;
	va_copy(again, ap);
	int length = vsnprintf(NULL, 0, format, again);
	va_end(again);
	if (length < 0)
		return "";
	char *out = get(d, (size_t)length + 1);
	vsnprintf(out, (size_t)length + 1, format, ap);
	return out;
}

__attribute__((format(printf, 2, 3))) static const char *format(Akuten *d, const char *fmt, ...) {
	va_list ap;
	va_start(ap, fmt);
	const char *out = vformat(d, fmt, ap);
	va_end(ap);
	return out;
}

/* Remembers the reason, for the caller to report */
__attribute__((format(printf, 2, 3))) static void *fail(Akuten *d, const char *fmt, ...) {
	va_list ap;
	va_start(ap, fmt);
	d->why = vformat(d, fmt, ap);
	va_end(ap);
	return NULL;
}

static void report(Akuten *d, const char *file, int line, const char *text) {
	PUSH(d, &d->errors, (Error){file, line, text});
}

static int line_of(const Context *c, const Line *l) { return c->line ? c->line : l->line; }

__attribute__((format(printf, 3, 4))) static void mistake(const Context *c, const Line *l, const char *fmt, ...) {
	va_list ap;
	va_start(ap, fmt);
	const char *text = vformat(c->d, fmt, ap);
	va_end(ap);
	report(c->d, c->file, line_of(c, l), c->in ? format(c->d, "in %s: %s", c->in, text) : text);
}

/* Whether that much more can be produced. Without a limit, a few nested loops could fill the memory. */
static bool spend(Akuten *d, size_t bytes) {
	d->made += bytes;
	if (d->made <= MAX_MADE)
		return true;
	if (!d->full)
		report(d, d->file, 1, "loops, calls and references produce too much");
	d->full = true;
	return false;
}

static bool is_space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static bool is_digit(char c) { return c >= '0' && c <= '9'; }
static bool is_word(char c) { return is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static bool starts(const char *s, const char *with) { return strncmp(s, with, strlen(with)) == 0; }

static const char *skip(const char *s) {
	while (is_space(*s))
		s++;
	return s;
}

static const char *trimmed(Akuten *d, const char *s, size_t length) {
	while (length && is_space(*s))
		s++, length--;
	while (length && is_space(s[length - 1]))
		length--;
	return copy(d, s, length);
}

/* Whether s is this word, and spaces */
static bool is_only(const char *s, const char *word) { return starts(s, word) && !*skip(s + strlen(word)); }

/* Length of the name at s, 0 if there is none */
static size_t name_length(const char *s) {
	size_t n = 0;
	if (!is_word(*s) || is_digit(*s))
		return 0;
	while (is_word(s[n]) || s[n] == '.' || s[n] == '-')
		n++;
	return n;
}

/* The names of loops and parameters have no dots and hyphens */
static size_t local_length(const char *s) {
	size_t n = 0;
	if (!is_word(*s) || is_digit(*s))
		return 0;
	while (is_word(s[n]))
		n++;
	return n;
}

static Strings split(Akuten *d, const char *s, char separator) {
	Strings out = {0};
	while (*s) {
		const char *end = strchr(s, separator);
		if (!end)
			end = s + strlen(s);
		const char *part = trimmed(d, s, (size_t)(end - s));
		if (*part)
			PUSH(d, &out, part);
		s = *end ? end + 1 : end;
	}
	return out;
}

static const char *join(Akuten *d, const Strings *list, const char *separator) {
	Buffer out = buffer(d);
	for (size_t i = 0; i < list->count; i++) {
		if (i)
			puts_to(&out, separator);
		puts_to(&out, list->at[i]);
	}
	return out.s;
}

/* Length of the UTF-8 character at s, 0 if it is none */
static size_t character(const unsigned char *s, size_t left) {
	size_t n = *s < 0x80 ? 1 : *s >= 0xc2 && *s < 0xe0 ? 2 : (*s & 0xf0) == 0xe0 ? 3 : *s >= 0xf0 && *s < 0xf5 ? 4 : 0;
	if (!n || n > left || !*s)
		return 0;
	for (size_t i = 1; i < n; i++)
		if ((s[i] & 0xc0) != 0x80)
			return 0;
	if ((*s == 0xe0 && s[1] < 0xa0) || (*s == 0xed && s[1] >= 0xa0) || (*s == 0xf0 && s[1] < 0x90) ||
		(*s == 0xf4 && s[1] >= 0x90))
		return 0;
	return n;
}

/* Text without a mark at the beginning, "\r" at the end of lines and anything that is not UTF-8 */
static const char *clean(Akuten *d, const char *s, size_t length) {
	Buffer out = buffer(d);
	size_t from = length >= 3 && memcmp(s, "\xef\xbb\xbf", 3) == 0 ? 3 : 0, i = from;
	while (i < length) {
		size_t returns = 0;
		while (i + returns < length && s[i + returns] == '\r')
			returns++;
		bool ends = returns && (i + returns == length || s[i + returns] == '\n');
		size_t n = returns ? returns : character((const unsigned char *)s + i, length - i);
		if (n && !ends) {
			i += n;
			continue;
		}
		put(&out, s + from, i - from);
		if (!ends)
			puts_to(&out, "\xef\xbf\xbd");
		i += n ? n : 1;
		from = i;
	}
	put(&out, s + from, length - from);
	return out.s;
}

static const char *read_file(Akuten *d, const char *path) {
	FILE *f = fopen(path, "rb");
	if (!f)
		return fail(d, "cannot read %s: %s", path, strerror(errno));
	Buffer text = buffer(d);
	char part[16384];
	size_t got;
	errno = 0;
	while ((got = fread(part, 1, sizeof part, f)) > 0)
		put(&text, part, got);
	int error = ferror(f) ? errno : 0;
	fclose(f);
	return error ? fail(d, "cannot read %s: %s", path, strerror(error)) : clean(d, text.s, text.length);
}

static Lines lines_of(Akuten *d, const char *text) {
	Lines out = {0};
	const char *s = text;
	for (int number = 1;; number++) {
		size_t length = strcspn(s, "\n"), start = (size_t)(s - text);
		PUSH(d, &out, (Line){copy(d, s, length), number, start, start + length + (s[length] == '\n')});
		if (!s[length])
			return out;
		s += length + 1;
	}
}

/* Definitions. Variables, lists, functions and maps share their names. Blocks and templates have their own. */

static unsigned hash(const char *s, size_t length) {
	unsigned h = 5381;
	while (length--)
		h = h * 33 + (unsigned char)*s++;
	return h % LENGTH(((Akuten *)0)->table);
}

static int space_of(int type) { return type < BLOCK ? VAR : type; }

static Item *find(const Akuten *d, int type, const char *name, size_t length) {
	for (Item *it = d->table[hash(name, length)]; it; it = it->chain)
		if (space_of(it->type) == space_of(type) && strncmp(it->name, name, length) == 0 && !it->name[length])
			return it; /* the newest one */
	return NULL;
}

static void define(Akuten *d, Item item) {
	size_t length = strlen(item.name);
	Item *old = find(d, item.type, item.name, length), *it = get(d, sizeof *it);
	Item **row = &d->table[hash(item.name, length)];
	if (old)
		old->replaced = true;
	*it = item;
	it->chain = *row;
	*row = it;
	PUSH(d, &d->items, it);
	d->changes++;
}

static const Scope *local(const Scope *scope, const char *name, size_t length) {
	for (; scope; scope = scope->outer)
		if (strncmp(scope->name, name, length) == 0 && !scope->name[length])
			return scope;
	return NULL;
}

/* Values */

/* A reference at s, and whether it has to be defined. Returns its length, 0 if there is none. */
static size_t reference(const char *s, const char **name, size_t *length, bool *strict) {
	*strict = starts(s, "!:=") || starts(s, "!:$");
	if (*strict) {
		*name = s + 3;
		*length = name_length(*name);
		const char *end = s[2] == '=' ? "=:!" : "$:!";
		return *length && starts(*name + *length, end) ? *length + 6 : 0;
	}
	if (*s != '$')
		return 0;
	bool braces = s[1] == '{';
	*name = s + 1 + braces;
	for (*length = 0; is_word((*name)[*length]);)
		++*length;
	return *length && (!braces || (*name)[*length] == '}') ? *length + 1 + 2 * (size_t)braces : 0;
}

static bool in_stack(const Stack *stack, const char *name) {
	for (; stack; stack = stack->outer)
		if (strcmp(stack->name, name) == 0)
			return true;
	return false;
}

static const char *from_environment(Akuten *d, const char *name) {
	const char *value = getenv(name);
	struct utsname system;
	if (value || strcmp(name, "OS") != 0 || uname(&system) != 0)
		return value ? clean(d, value, strlen(value)) : "";
	char *out = copy(d, system.sysname, strlen(system.sysname));
	for (char *s = out; *s; s++)
		*s = (char)tolower((unsigned char)*s);
	return out;
}

static const char *value_of(Akuten *d, const Item *it, unsigned flags, const Stack *stack);

/* Replaces references by what they stand for, or returns NULL after a mistake */
static const char *expand(Akuten *d, const char *s, unsigned flags, const Stack *stack, const Scope *scope) {
	if (!strchr(s, '$') && !strstr(s, "!:="))
		return s;
	Buffer out = buffer(d);
	while (*s) {
		const char *name, *value = NULL;
		size_t length;
		bool strict;
		size_t whole = *s == '$' || *s == '!' ? reference(s, &name, &length, &strict) : 0;
		if (!whole) {
			size_t plain = 1 + strcspn(s + 1, "$!");
			put(&out, s, plain);
			s += plain;
			continue;
		}
		name = copy(d, name, length);
		const Scope *in = local(scope, name, length);
		const Item *it = in ? NULL : find(d, VAR, name, length);
		if (in) {
			value = flags & ENVIRONMENT ? expand(d, in->value, flags, stack, NULL) : in->value;
		} else if (it && !in_stack(stack, name)) {
			value = value_of(d, it, flags, stack);
		} else if (strict) {
			return fail(d, it ? "%s refers to itself" : "nothing is called %s", name);
		} else if (flags & ENVIRONMENT) {
			value = from_environment(d, name);
		} else {
			value = copy(d, s, whole);
		}
		if (!value)
			return NULL;
		size_t added = strlen(value);
		if (!spend(d, added))
			return fail(d, "%s gets too long", name);
		put(&out, value, added);
		s += whole;
	}
	return out.s;
}

/* The items of a list: names of variables, or text */
static bool items_of(Akuten *d, const Item *list, unsigned flags, const Stack *stack, Strings *out) {
	Stack here = {list->name, stack, stack ? stack->depth + 1 : 1};
	Strings parts = split(d, list->value, ',');
	for (size_t i = 0; i < parts.count; i++) {
		const Item *it = find(d, VAR, parts.at[i], strlen(parts.at[i]));
		const char *value = it && it->type == VAR && !in_stack(&here, it->name)
								? value_of(d, it, flags, &here)
								: expand(d, parts.at[i], flags, &here, NULL);
		if (!value)
			return false;
		PUSH(d, out, value);
	}
	return true;
}

static const char *call_function(Akuten *d, const Item *function);

static const char *value_of(Akuten *d, const Item *it, unsigned flags, const Stack *stack) {
	Stack here = {it->name, stack, stack ? stack->depth + 1 : 1};
	Strings items = {0};
	if (here.depth > MAX_REFERENCES)
		return fail(d, "too many references inside each other at %s", it->name);
	switch (it->type) {
	case VAR:
		return expand(d, it->value, flags, &here, NULL);
	case LIST:
		return items_of(d, it, flags, stack, &items) ? join(d, &items, ", ") : NULL;
	case MAP:
		return fail(d, "%s is a map, its values are called %s.KEY", it->name, it->name);
	}
	if (flags & KEEP)
		return format(d, "!:=%s=:!", it->name);
	if (!d->run) {
		d->needs_run = true;
		return d->rendering ? NOT_RUN
							: fail(d, "the function %s is needed, but functions were not allowed to run", it->name);
	}
	Item *function = (Item *)it;
	if (function->ran != d->changes) {
		function->output = call_function(d, function);
		function->ran = d->changes;
	}
	return function->output ? function->output
							: fail(d, "the function %s failed or took over %g seconds", it->name, d->timeout);
}

/* The next variable or list in a map. Everything called map.KEY is part of it. */
static const Item *next_entry(const Akuten *d, const Item *map, size_t *i, const char **key) {
	size_t length = strlen(map->name);
	while (*i < d->items.count) {
		const Item *it = d->items.at[(*i)++];
		if (!it->replaced && (it->type == VAR || it->type == LIST) && strncmp(it->name, map->name, length) == 0 &&
			it->name[length] == '.' && it->name[length + 1]) {
			*key = it->name + length + 1;
			return it;
		}
	}
	return NULL;
}

/* Functions in other languages */

static const char *program_of(const char *kind) {
	static const char *known[][2] = {{"sh", "bash"}, {"bash", "bash"}, {"python", "python3"}, {"py", "python3"}};
	for (size_t i = 0; i < LENGTH(known); i++)
		if (strcmp(known[i][0], kind) == 0)
			return known[i][1];
	return NULL;
}

static void quote(Buffer *b, const char *s) {
	puts_to(b, "'");
	for (; *s; s++)
		put(b, *s == '\'' ? "'\\''" : s, *s == '\'' ? 4 : 1);
	puts_to(b, "'");
}

static double now(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* What the program prints with code as its input, or NULL. It has a process group of its own, which is killed when
 * time is up, or when a signal such as Ctrl+C comes. */
static const char *output_of(Akuten *d, const char *program, const Buffer *code, char **environment) {
	char *arguments[] = {(char *)program, "-", NULL};
	int fds[2], status = 0;
	pid_t pid = -1, ended = 0;
	FILE *input = tmpfile(); /* no pipe, as nobody may read from that */
	if (!input)
		return NULL;
	if (fwrite(code->s, 1, code->length, input) != code->length || fflush(input) != 0 ||
		lseek(fileno(input), 0, SEEK_SET) != 0 || pipe(fds) != 0) {
		fclose(input);
		return NULL;
	}
	fcntl(fileno(input), F_SETFD, FD_CLOEXEC);
	fcntl(fds[0], F_SETFD, FD_CLOEXEC);
	fcntl(fds[1], F_SETFD, FD_CLOEXEC);
	fcntl(fds[0], F_SETFL, O_NONBLOCK);

	static const int stops[] = {SIGINT, SIGTERM, SIGHUP, SIGQUIT};
	sigset_t blocked, old, pending;
	sigemptyset(&blocked);
	sigaddset(&blocked, SIGCHLD); /* a handler of the program could take the exit status */
	for (size_t i = 0; i < LENGTH(stops); i++) {
		struct sigaction action;
		if (sigaction(stops[i], NULL, &action) == 0 && action.sa_handler != SIG_IGN) /* as with nohup */
			sigaddset(&blocked, stops[i]);
	}
	pthread_sigmask(SIG_BLOCK, &blocked, &old);

	posix_spawn_file_actions_t files;
	posix_spawnattr_t attributes;
	posix_spawn_file_actions_init(&files);
	posix_spawn_file_actions_adddup2(&files, fileno(input), STDIN_FILENO);
	posix_spawn_file_actions_adddup2(&files, fds[1], STDOUT_FILENO);
	posix_spawnattr_init(&attributes);
	posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK);
	posix_spawnattr_setpgroup(&attributes, 0);
	posix_spawnattr_setsigmask(&attributes, &old);
	if (posix_spawnp(&pid, program, &files, &attributes, arguments, environment) != 0)
		pid = -1;
	posix_spawn_file_actions_destroy(&files);
	posix_spawnattr_destroy(&attributes);
	close(fds[1]);
	fclose(input);

	Buffer out = buffer(d);
	bool open = true, stopped = false;
	double end = now() + d->timeout;
	while (pid > 0) {
		/* until it ends, not until the pipe closes: a program that it started may keep that open */
		ended = waitpid(pid, &status, WNOHANG);
		char part[4096];
		ssize_t got = 0;
		while (open && out.length <= MAX_OUTPUT && (got = read(fds[0], part, sizeof part)) > 0)
			put(&out, part, (size_t)got);
		if (open && got == 0)
			open = false;
		if (ended)
			break;
		sigpending(&pending);
		for (size_t i = 0; i < LENGTH(stops); i++)
			stopped = stopped || sigismember(&pending, stops[i]) == 1;
		if (stopped || out.length > MAX_OUTPUT || now() > end) {
			kill(-pid, SIGKILL);
			waitpid(pid, NULL, 0);
			break;
		}
		poll(&(struct pollfd){.fd = fds[0], .events = POLLIN}, open, open ? 10 : 1);
	}
	close(fds[0]);
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	if (pid <= 0 || ended != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0 || out.length > MAX_OUTPUT)
		return NULL;
	while (out.length && is_space(out.s[out.length - 1]))
		out.length--;
	return clean(d, out.s, out.length);
}

static const char *call_function(Akuten *d, const Item *function) {
	const char *program = program_of(function->kind);
	bool bash = program && strcmp(program, "bash") == 0;
	Buffer code = buffer(d);
	Strings environment = {0};
	for (char **e = environ; *e; e++)
		if (!find(d, VAR, *e, strcspn(*e, "=")))
			PUSH(d, &environment, *e);

	for (size_t i = 0; i < d->items.count; i++) {
		const Item *it = d->items.at[i];
		bool plain = !strpbrk(it->name, ".-"); /* bash can have a variable of this name */
		if (it->replaced || it->type > MAP || it->type == FUNCTION)
			continue;
		if (it->type == VAR) {
			const char *value = value_of(d, it, KEEP, NULL);
			if (value) /* else it is reported where it is used */
				PUSH(d, &environment, format(d, "%s=%s", it->name, value));
		} else if (it->type == LIST) {
			Strings items = {0};
			if (!items_of(d, it, KEEP, NULL, &items))
				continue;
			PUSH(d, &environment, format(d, "%s=%s", it->name, join(d, &items, "\n")));
			if (!bash || !plain)
				continue;
			puts_to(&code, format(d, "%s=(", it->name));
			for (size_t j = 0; j < items.count; j++) {
				quote(&code, items.at[j]);
				puts_to(&code, " ");
			}
			puts_to(&code, ")\n");
		} else {
			Buffer pairs = buffer(d), table = buffer(d);
			const Item *entry;
			const char *key;
			for (size_t j = 0; (entry = next_entry(d, it, &j, &key));) {
				const char *value = value_of(d, entry, KEEP, NULL);
				if (!value)
					continue;
				puts_to(&pairs, format(d, "%s%s=%s", pairs.length ? "\n" : "", key, value));
				puts_to(&table, format(d, "[%s]=", key));
				quote(&table, value);
				puts_to(&table, " ");
			}
			if (bash && plain)
				puts_to(&code, format(d, "declare -A %s=(%s)\n", it->name, table.s));
			else
				PUSH(d, &environment, format(d, "%s=%s", it->name, pairs.s));
		}
	}
	PUSH(d, &environment, NULL);
	puts_to(&code, function->value);
	return output_of(d, program ? program : function->kind, &code, (char **)environment.at);
}

static bool is_installed(Akuten *d, const char *program) {
	const char *path = getenv("PATH");
	Strings folders = split(d, path ? path : "", ':');
	for (size_t i = 0; i < folders.count; i++)
		if (access(format(d, "%s/%s", folders.at[i], program), X_OK) == 0)
			return true;
	return false;
}

/* Numbers */

static bool to_number(const char *s, double *out) {
	const char *start = s;
	size_t digits = 0;
	s += *s == '+' || *s == '-';
	for (; is_digit(*s); s++)
		digits++;
	if (*s == '.')
		for (s++; is_digit(*s); s++)
			digits++;
	if (!digits)
		return false;
	if (*s == 'e' || *s == 'E') {
		s += 1 + (s[1] == '+' || s[1] == '-');
		if (!is_digit(*s))
			return false;
		while (is_digit(*s))
			s++;
	}
	if (*s)
		return false;
	*out = strtod(start, NULL);
	return isfinite(*out);
}

static bool to_integer(const char *s, long long *out) {
	const char *digits = s + (*s == '+' || *s == '-');
	size_t length = strspn(digits, "0123456789");
	if (!length || length > 18 || digits[length])
		return false;
	*out = strtoll(s, NULL, 10);
	return true;
}

/* 1 for on, 0 for off, -1 for anything else */
static int to_switch(const char *s) {
	static const char *words[] = {"off", "on", "no", "yes", "false", "true", "0", "1"};
	for (size_t i = 0; i < LENGTH(words); i++)
		if (strcasecmp(s, words[i]) == 0)
			return i % 2;
	return -1;
}

/* Conditions. The functions return 1, 0, or -1 after a mistake. What does not matter any more is read, but not live. */

typedef struct {
	const Context *c;
	const char *s;
	int depth;
} Condition;

static int bad(Condition *x, const char *want) {
	fail(x->c->d, "expected %s in the condition%s%s", want, *x->s ? " at " : "", x->s);
	return -1;
}

static const char *operand(Condition *x, bool live) {
	Akuten *d = x->c->d;
	Buffer raw = buffer(d);
	const char *name;
	size_t length;
	bool strict;
	x->s = skip(x->s);
	if (*x->s == '"') {
		for (x->s++; *x->s != '"'; x->s++) {
			if (*x->s == '\\' && (x->s[1] == '"' || x->s[1] == '\\'))
				x->s++;
			if (!*x->s)
				return bad(x, "a closing \""), NULL;
			put(&raw, x->s, 1);
		}
		x->s++;
	} else {
		while (*x->s && !is_space(*x->s)) {
			length = reference(x->s, &name, &length, &strict);
			if (!length && strchr("!=<>&|()\"", *x->s))
				break;
			put(&raw, x->s, length ? length : 1);
			x->s += length ? length : 1;
		}
		if (!raw.length)
			return bad(x, "a value"), NULL;
	}
	return live ? expand(d, raw.s, ENVIRONMENT, NULL, x->c->scope) : raw.s;
}

static int comparison(Condition *x, bool live) {
	static const char *operators[] = {"==", "!=", "<=", ">=", "<", ">"};
	const char *left = operand(x, live), *right;
	size_t which = 0;
	double a, b;
	if (!left)
		return -1;
	x->s = skip(x->s);
	while (which < LENGTH(operators) && !starts(x->s, operators[which]))
		which++;
	if (which == LENGTH(operators))
		return *left && to_switch(left) != 0;
	x->s += strlen(operators[which]);
	if (!(right = operand(x, live)))
		return -1;
	if (!live)
		return 0;
	bool numbers = to_number(left, &a) && to_number(right, &b);
	if (which < 2)
		return (numbers ? a == b : strcmp(left, right) == 0) == (which == 0);
	if (!numbers) {
		fail(x->c->d, "%s needs numbers, not \"%s\" and \"%s\"", operators[which], left, right);
		return -1;
	}
	return which == 2 ? a <= b : which == 3 ? a >= b : which == 4 ? a < b : a > b;
}

static int any(Condition *x, bool live);

static int negation(Condition *x, bool live) {
	const char *name;
	size_t length;
	bool strict;
	int out;
	x->s = skip(x->s);
	if (*x->s != '(' && (*x->s != '!' || reference(x->s, &name, &length, &strict)))
		return comparison(x, live);
	if (++x->depth > MAX_PARENTHESES)
		return bad(x, "fewer parentheses");
	if (*x->s++ == '!') {
		out = negation(x, live);
		out = out < 0 ? out : !out;
	} else {
		out = any(x, live);
		x->s = skip(x->s);
		if (out >= 0 && *x->s++ != ')')
			return x->s--, bad(x, "a closing )");
	}
	x->depth--;
	return out;
}

static int all(Condition *x, bool live) {
	int out = negation(x, live);
	while (out >= 0 && (x->s = skip(x->s), starts(x->s, "&&"))) {
		x->s += 2;
		int next = negation(x, live && out);
		out = next < 0 ? next : out && next;
	}
	return out;
}

static int any(Condition *x, bool live) {
	int out = all(x, live);
	while (out >= 0 && (x->s = skip(x->s), starts(x->s, "||"))) {
		x->s += 2;
		int next = all(x, live && !out);
		out = next < 0 ? next : out || next;
	}
	return out;
}

static int test(const Context *c, const char *condition) {
	Condition x = {c, condition, 0};
	int out = any(&x, true);
	return out >= 0 && *skip(x.s) ? bad(&x, "&& or ||") : out;
}

/* What render shows */

static void show_span(const Context *c, size_t start, size_t end) {
	if (c->shown && !c->made)
		PUSH(c->d, &c->d->spans, (Span){start, end});
}

static void show_piece(const Context *c, const char *text, const char *name) {
	if (c->shown)
		PUSH(c->d, &c->d->pieces, (Piece){c->d->spans.count - 1, text, name});
}

static void show_text(const Context *c, const char *s, size_t length) {
	if (c->shown && c->made && length)
		show_piece(c, copy(c->d, s, length), NULL);
}

/* The line as it is */
static void show_line(const Context *c, const Line *l) {
	show_text(c, l->s, strlen(l->s));
	show_text(c, "\n", 1);
}

/* Lines */

static void walk(const Context *c, const Line *lines, size_t count);

/* The kind of statement that begins with this line, 0 if none does */
static char opener(const char *s) { return starts(s, "!:") && s[2] && strchr("<?@({", s[2]) ? s[2] : 0; }

static const char *closer(char type) {
	return type == '<' ? ">:!" : type == '?' ? "?:!" : type == '@' ? "@:!" : type == '(' ? "):!" : "}:!";
}

/* The line that ends the block before from. 0 if there is none. */
static size_t block_end(const Line *lines, size_t from, size_t count) {
	for (; from < count; from++)
		if (is_only(skip(lines[from].s), ">:!"))
			return from;
	return 0;
}

/* The line that ends a statement of this type, or its next |:?. 0 if there is none, and unclosed is the statement that
 * does not end. from is after its first line. */
static size_t statement_end(const Line *lines, size_t from, size_t count, char type, bool block, bool branches, int depth,
							size_t *unclosed) {
	size_t begin = from - 1;
	bool fence = false;
	block = block || type == '{';
	for (; from < count && depth < MAX_PARENTHESES; from++) {
		const char *s = skip(lines[from].s);
		bool mark = !block && starts(lines[from].s, "```");
		fence = fence != mark;
		if (fence || mark || starts(s, ";;"))
			continue;
		if (is_only(s, closer(type)) || (branches && type == '?' && starts(s, "|:?")))
			return from;
		char inner = opener(s);
		if (inner == '<' && !block) {
			size_t end = block_end(lines, from + 1, count);
			from = end ? end : from;
		} else if (inner && inner != '<') {
			size_t end = statement_end(lines, from + 1, count, inner, block, false, depth + 1, unclosed);
			if (!end)
				return 0;
			from = end;
		}
	}
	*unclosed = begin;
	return 0;
}

/* A call at s, after its !:>. Returns what follows it, or NULL. */
static const char *read_call(Akuten *d, const char *s, const char **name, Strings *arguments) {
	size_t length = name_length(s = skip(s));
	*name = copy(d, s, length);
	s = skip(s + length);
	if (!length || *s++ != '(')
		return fail(d, "expected !:> name(value, value) <:!");
	s = skip(s);
	while (*s != ')' || arguments->count) {
		Buffer value = buffer(d);
		s = skip(s);
		if (*s == '"') {
			for (s++; *s && *s != '"'; s++) {
				s += *s == '\\' && (s[1] == '"' || s[1] == '\\');
				put(&value, s, 1);
			}
			if (!*s)
				return fail(d, "a \" is missing in the call of %s", *name);
			s = skip(s + 1);
			PUSH(d, arguments, value.s);
		} else {
			const char *start = s;
			for (int depth = 0; *s && (depth || (*s != ',' && *s != ')')); s++)
				depth += *s == '(' ? 1 : *s == ')' ? -1 : 0;
			const char *text = trimmed(d, start, (size_t)(s - start));
			if (!*text)
				return fail(d, "a value is missing in the call of %s", *name);
			PUSH(d, arguments, text);
		}
		if (*s == ')')
			break;
		if (*s++ != ',')
			return fail(d, "expected , or ) in the call of %s", *name);
	}
	s = skip(s + 1);
	return starts(s, "<:!") ? s + 3 : fail(d, "no <:! ends the call of %s", *name);
}

enum { CALLS = 1, DOLLARS = 2 }; /* what fill() replaces besides !:$name$:! */
static const char *fill(const Context *c, const Line *l, const char *s, unsigned flags);

/* The surroundings of what is called, or false after a mistake */
static bool enter_call(const Context *c, const Line *l, const char *name, const Strings *arguments, Context *in,
					   const Item **called) {
	Akuten *d = c->d;
	const Item *it = *called = find(d, TEMPLATE, name, strlen(name));
	if (!it) {
		mistake(c, l, "no function is called %s up to here", name);
		return false;
	}
	if (arguments->count != it->parameters.count) {
		mistake(c, l, "%s needs %zu values, not %zu", name, it->parameters.count, arguments->count);
		return false;
	}
	*in = *c;
	in->scope = it->scope;
	in->line = line_of(c, l);
	in->in = name;
	in->depth++;
	for (size_t i = 0; i < arguments->count; i++) {
		const char *value = fill(c, l, arguments->at[i], CALLS | DOLLARS);
		if (!value)
			return false;
		if (!(value = expand(d, value, KEEP, NULL, NULL))) {
			mistake(c, l, "%s", d->why);
			return false;
		}
		Scope *scope = get(d, sizeof *scope);
		*scope = (Scope){it->parameters.at[i], value, in->scope};
		in->scope = scope;
	}
	return true;
}

static bool defines(const char *s) {
	const char *name;
	size_t length;
	bool strict;
	while ((s = strstr(s, "!:"))) {
		if ((s[2] == '=' || s[2] == '.') && !reference(s, &name, &length, &strict))
			return true;
		s += 2;
	}
	return false;
}

/* Puts local values and the results of calls into a line. Returns NULL after a mistake, which is reported. */
static const char *fill(const Context *c, const Line *l, const char *s, unsigned flags) {
	Akuten *d = c->d;
	if (!(c->scope && strchr(s, '$')) && !(flags & CALLS && strstr(s, "!:>")))
		return s;
	Buffer out = buffer(d);
	while (*s) {
		const char *end, *word;
		size_t length, whole = flags & DOLLARS || *s == '!' ? reference(s, &word, &length, &(bool){0}) : 0;
		const Scope *in = whole && s[2] != '=' ? local(c->scope, word, length) : NULL;
		if (*s == '`' && flags & CALLS && !c->out && (end = strchr(s + 1, '`')) && end > s + 1) {
			put(&out, s, (size_t)(end + 1 - s));
			s = end + 1;
		} else if (in) {
			puts_to(&out, in->value);
			s += whole;
		} else if (flags & CALLS && starts(s, "!:>")) {
			const char *name;
			Strings arguments = {0};
			Context inner;
			const Item *called;
			Lines lines = {0};
			if (!(s = read_call(d, s + 3, &name, &arguments))) {
				mistake(c, l, "%s", d->why);
				return NULL;
			}
			if (!enter_call(c, l, name, &arguments, &inner, &called))
				return NULL;
			inner.out = &lines;
			inner.shown = false;
			size_t errors = d->errors.count;
			walk(&inner, called->lines.at, called->lines.count);
			if (d->errors.count > errors)
				return NULL;
			if (lines.count && defines(lines.at[0].s)) {
				mistake(c, l, "%s defines something, so its call has to be a line of its own", name);
				return NULL;
			}
			if (lines.count > 1) {
				mistake(c, l, "%s gives %zu lines, so its call has to be a line of its own", name, lines.count);
				return NULL;
			}
			if (lines.count)
				puts_to(&out, lines.at[0].s);
		} else {
			put(&out, s++, 1);
		}
	}
	return spend(d, out.length) ? out.s : NULL;
}

static bool has_ending(const char *path) {
	size_t length = strlen(path);
	return length >= 7 && strcasecmp(path + length - 7, ".akuten") == 0;
}

static void include(const Context *c, const Line *l, const char *names) {
	Akuten *d = c->d;
	const char *slash = strrchr(c->file, '/'), *home = getenv("HOME");
	const char *paths = expand(d, names, 0, NULL, NULL);
	if (!paths) {
		mistake(c, l, "%s", d->why);
		return;
	}
	Strings list = split(d, paths, ',');
	for (size_t i = 0; i < list.count; i++) {
		const char *path = list.at[i], *text;
		char *real;
		bool open = false;
		if (starts(path, "~/"))
			path = format(d, "%s%s", home ? home : "", path + 1);
		else if (*path != '/' && slash)
			path = format(d, "%.*s/%s", (int)(slash - c->file), c->file, path);
		if (!has_ending(path)) {
			mistake(c, l, "%s is not an .AKUTEN file", path);
			continue;
		}
		if ((real = realpath(path, NULL))) {
			for (const Files *f = c->files; f; f = f->outer)
				open = open || strcmp(f->path, real) == 0;
			Files files = {copy(d, real, strlen(real)), c->files};
			free(real);
			if (open) {
				mistake(c, l, "%s includes itself", path);
			} else if (!(text = read_file(d, path))) {
				mistake(c, l, "%s", d->why);
			} else {
				Context in = {.d = d, .file = path, .files = &files, .depth = c->depth + 1};
				Lines lines = lines_of(d, text);
				walk(&in, lines.at, lines.count);
			}
		} else {
			mistake(c, l, "cannot read %s: %s", path, strerror(errno));
		}
	}
}

/* The definitions and references in a line */
static void scan(const Context *c, const Line *l) {
	Akuten *d = c->d;
	const char *s = fill(c, l, l->s, CALLS), *text = s, *plain = s;
	size_t spans = d->spans.count, pieces = d->pieces.count;
	bool own = !c->made, has_list = false, has_text = false;
	Context made = *c;
	if (!s) {
		show_line(c, l);
		return;
	}
	if (own && s != l->s) { /* the whole line is replaced */
		show_span(c, l->start, l->start + strlen(l->s));
		made.made = true;
		c = &made;
	}
	while (*s) {
		const char *end, *name;
		size_t length;
		bool strict, list;
		if (*s == '`' && (end = strchr(s + 1, '`')) && end > s + 1) {
			has_text = true;
			s = end + 1;
			continue;
		}
		if (!starts(s, "!:=") && !starts(s, "!:.") && !starts(s, "!:$")) {
			has_text = has_text || !is_space(*s);
			s++;
			continue;
		}
		size_t whole = reference(s, &name, &length, &strict);
		if (whole || s[2] == '$') {
			has_text = true;
			if (whole) {
				show_text(c, plain, (size_t)(s - plain));
				show_span(c, l->start + (size_t)(s - text), l->start + (size_t)(s - text) + whole);
				show_piece(c, NULL, copy(d, name, length));
				plain = s + whole;
			}
			s += whole ? whole : 3;
			continue;
		}
		list = s[2] == '.';
		name = s + 3;
		length = name_length(name);
		if (!length || name[length] != '=' || !(end = strstr(name + length + 1, list ? ".:!" : "=:!"))) {
			mistake(c, l, "expected !:=name=value=:! or !:.name=item, item.:!: %s", s);
			has_text = true;
			break;
		}
		const char *value = trimmed(d, name + length + 1, (size_t)(end - name) - length - 1);
		name = copy(d, name, length);
		if (c->scope && !(value = fill(c, l, value, DOLLARS)))
			break;
		show_text(c, plain, (size_t)(s - plain));
		show_span(c, l->start + (size_t)(s - text), l->start + (size_t)(end - text) + 3);
		if (list) {
			has_list = true;
		} else {
			bool file = strcmp(name, "include") == 0;
			has_text = has_text || !file || *value;
			show_piece(c, value, file ? NULL : name);
		}
		plain = s = end + 3;
		if (strcmp(name, "include") == 0)
			include(c, l, value);
		else
			define(d, (Item){.type = list ? LIST : VAR, .name = name, .value = value, .file = c->file, .line = line_of(c, l)});
	}
	if (has_list && !has_text) { /* a line with nothing but lists disappears */
		d->spans.count = spans;
		d->pieces.count = pieces;
		if (own) {
			made.made = false;
			show_span(&made, l->start, l->end);
		}
		return;
	}
	show_text(c, plain, strlen(plain));
	if (!own)
		show_text(c, "\n", 1);
}

static int format_of(const Akuten *d, const char *kind) {
	size_t length = strlen(kind), base = strcspn(kind, ".");
	const Akuten *schema = d->schema;
	int out = 0;
	for (size_t i = 0; schema && i < schema->kinds.count; i++) {
		const Kind *k = &schema->kinds.at[i];
		if (strcmp(k->name, kind) == 0)
			return k->format;
		if (base < length && strncmp(k->name, kind, base) == 0 && !k->name[base])
			out = k->format;
	}
	return out;
}

/* !:< name:kind */
static bool read_header(Akuten *d, const char *header, Item *item) {
	const char *name = skip(header + 3);
	size_t length = name_length(name), kind = 0;
	const char *word = name + length + 1;
	while (length && name[length] == ':' && (is_word(word[kind]) || (word[kind] && strchr("+.-", word[kind]))))
		kind++;
	if (!kind || *skip(word + kind))
		return false;
	item->name = copy(d, name, length);
	item->kind = copy(d, word, kind);
	return true;
}

static void read_block(const Context *c, const Line *l, const Line *lines, size_t count, Item item) {
	Akuten *d = c->d;
	int form = format_of(d, item.kind);
	item.type = FUNCTION;
	item.file = c->file;
	item.line = line_of(c, l);
	if (form)
		item.type = BLOCK;
	if (form == ENTRIES || form == LINES) {
		Context in = *c;
		in.out = &item.lines;
		in.shown = false;
		in.depth++;
		walk(&in, lines, count);
	} else {
		Buffer body = buffer(d);
		for (size_t i = 0; i < count; i++) {
			const char *s = fill(c, &lines[i], lines[i].s, 0);
			if (!s)
				return;
			puts_to(&body, s);
			puts_to(&body, "\n");
		}
		item.value = body.s;
	}
	define(d, item);
}

/* !:( name(parameter, parameter) */
static void read_template(const Context *c, const Line *l, const Line *lines, size_t count) {
	Akuten *d = c->d;
	const char *header = fill(c, l, skip(l->s), 0);
	if (!header)
		return;
	const char *name = skip(header + 3), *s, *end;
	size_t length = name_length(name);
	Item item = {.type = TEMPLATE, .file = c->file, .line = line_of(c, l), .name = copy(d, name, length), .scope = c->scope};
	s = skip(name + length);
	if (!length || *s != '(' || !(end = strchr(s, ')')) || *skip(end + 1)) {
		mistake(c, l, "expected !:( name(parameter, parameter)");
		return;
	}
	item.parameters = split(d, copy(d, s + 1, (size_t)(end - s - 1)), ',');
	for (size_t i = 0; i < item.parameters.count; i++) {
		const char *parameter = item.parameters.at[i];
		if (parameter[local_length(parameter)]) {
			mistake(c, l, "\"%s\" cannot be the name of a parameter", parameter);
			return;
		}
	}
	item.lines = (Lines){(Line *)lines, count, count};
	define(d, item);
}

/* "key -> value" */
static bool read_entry(Akuten *d, const char *s, const char **key, const char **value) {
	const char *arrow = strstr(s, "->");
	if (arrow) {
		*key = trimmed(d, s, (size_t)(arrow - s));
		*value = trimmed(d, arrow + 2, strlen(arrow + 2));
	}
	return (arrow && **key && **value) || fail(d, "expected key -> value, not \"%s\"", s);
}

/* !:{ name = */
static void read_map(const Context *c, const Line *l, const Line *lines, size_t count) {
	Akuten *d = c->d;
	const char *header = fill(c, l, skip(l->s), 0), *name = header ? skip(header + 3) : "";
	size_t length = name_length(name);
	const char *rest = skip(name + length);
	Lines entries = {0};
	if (!header)
		return;
	if (!length || *skip(rest + (*rest == '=')) || name[length - 1] == '.') {
		mistake(c, l, "expected !:{ name =");
		return;
	}
	name = copy(d, name, length);
	Context in = *c;
	in.out = &entries;
	in.shown = false;
	in.depth++;
	walk(&in, lines, count);
	for (size_t i = 0; i < entries.count; i++) {
		const char *key, *value;
		Line *at = &entries.at[i];
		if (!read_entry(d, at->s, &key, &value)) {
			report(d, c->file, at->line, d->why);
			continue;
		}
		const char *whole = format(d, "%s.%s", name, key);
		if (whole[name_length(whole)])
			report(d, c->file, at->line, format(d, "the key \"%s\" may only have letters, digits, _, - and .", key));
		else
			define(d, (Item){.type = VAR, .name = whole, .value = value, .file = c->file, .line = at->line});
	}
	define(d, (Item){.type = MAP, .name = name, .value = "", .file = c->file, .line = line_of(c, l)});
}

/* !:? condition, |:? condition, |:? */
static void branch(const Context *c, const Context *in, const Line *lines, size_t end) {
	size_t at = 0, from = 0, to = 0, unused;
	bool decided = false, otherwise = false;
	for (;;) {
		size_t next = statement_end(lines, at + 1, end + 1, '?', c->out != NULL, true, 0, &unused);
		const char *condition = skip(skip(lines[at].s) + 3);
		bool is_else = at && !*condition;
		if (otherwise) {
			mistake(c, &lines[at], "nothing can follow a |:? without a condition");
		} else if (!decided) {
			int yes = is_else ? 1 : test(c, condition);
			if (yes < 0)
				mistake(c, &lines[at], "%s", c->d->why);
			if (yes > 0)
				from = at + 1, to = next;
			decided = yes != 0;
		}
		otherwise = otherwise || is_else;
		if (next >= end || !next)
			break;
		at = next;
	}
	walk(in, lines + from, to - from);
}

/* !:@ name in source, or !:@ key, value in map */
static void loop(const Context *c, Context *in, const Line *lines, size_t end) {
	Akuten *d = c->d;
	const char *header = fill(c, lines, skip(lines->s), 0), *s = header ? skip(header + 3) : "", *names[2];
	size_t count = 0, length;
	if (!header)
		return;
	while (count < 2 && (length = local_length(s))) {
		names[count++] = copy(d, s, length);
		s = skip(s + length);
		if (*s != ',')
			break;
		s = skip(s + 1);
	}
	if (!count || !starts(s, "in") || !is_space(s[2])) {
		mistake(c, lines, "expected !:@ name in list, or !:@ key, value in map");
		return;
	}
	s = skip(s + 2);
	length = name_length(s);
	if (!length || *skip(s + length)) {
		mistake(c, lines, "expected the name of a list or map after in, not \"%s\"", s);
		return;
	}
	const Scope *scope = local(c->scope, s, length);
	const Item *it = scope ? NULL : find(d, VAR, s, length);
	Strings firsts = {0}, seconds = {0};
	bool fine = true;
	if (!scope && !it) {
		mistake(c, lines, "nothing is called %.*s up to here", (int)length, s);
		return;
	}
	if (count == 2 && (scope || it->type != MAP)) {
		mistake(c, lines, "%.*s is not a map, so it has no keys", (int)length, s);
		return;
	}
	if (scope) {
		firsts = split(d, scope->value, ',');
	} else if (it->type == MAP) {
		const Item *entry;
		const char *key, *value;
		for (size_t i = 0; fine && (entry = next_entry(d, it, &i, &key));) {
			PUSH(d, &firsts, key);
			if (count == 2 && (fine = (value = value_of(d, entry, KEEP, NULL)) != NULL))
				PUSH(d, &seconds, value);
		}
	} else if (it->type == LIST) {
		fine = items_of(d, it, KEEP, NULL, &firsts);
	} else { /* text with commas */
		const char *value = value_of(d, it, 0, NULL);
		fine = value != NULL;
		firsts = split(d, fine ? value : "", ',');
	}
	if (!fine) {
		mistake(c, lines, "%s", d->why);
		return;
	}
	for (size_t i = 0; i < firsts.count && spend(d, 64); i++) {
		Scope *inner = get(d, 2 * sizeof *inner);
		inner[0] = (Scope){names[0], firsts.at[i], c->scope};
		if (count == 2)
			inner[1] = (Scope){names[1], seconds.at[i], &inner[0]};
		in->scope = &inner[count - 1];
		walk(in, lines + 1, end - 1);
	}
}

static bool is_stray(const char *s) {
	return is_only(s, "?:!") || is_only(s, "@:!") || is_only(s, "):!") || is_only(s, "}:!") || starts(s, "|:?");
}

static void walk(const Context *c, const Line *lines, size_t count) {
	Akuten *d = c->d;
	bool fence = false;
	if (count && c->depth > MAX_NESTING) {
		mistake(c, lines, "too much is nested here, or a function calls itself without an end");
		return;
	}
	for (size_t i = 0; i < count && !d->full; i++) {
		const Line *l = &lines[i];
		const char *s = skip(l->s);
		if (c->made && !spend(d, strlen(l->s) + 64))
			return;
		if (!c->out) {
			bool mark = starts(l->s, "```");
			fence = fence != mark;
			if (fence || mark || starts(s, ";;")) {
				show_line(c, l);
				continue;
			}
		} else if (!*s || starts(s, ";;")) {
			continue;
		}

		char type = opener(s);
		Context in = *c;
		in.made = true;
		in.depth++;
		if (type == '<' && !c->out) {
			size_t end = block_end(lines, i + 1, count);
			const char *header = fill(c, l, s, 0);
			Item item = {0};
			if (!header || !read_header(d, header, &item) || !end) {
				if (header)
					mistake(c, l, item.name ? "no line with >:! ends this block" : "expected !:< name:kind");
				show_line(c, l);
				continue;
			}
			read_block(c, l, l + 1, end - i - 1, item);
			show_span(c, l->start, lines[end].end);
			i = end;
		} else if (type && type != '<') {
			size_t unclosed = 0, end = statement_end(lines, i + 1, count, type, c->out != NULL, false, 0, &unclosed);
			if (!end) { /* what comes after it could be meant for one case only, so nothing of it counts */
				mistake(c, &lines[unclosed], "no line with %s ends this", closer(opener(skip(lines[unclosed].s))));
				for (; i < count; i++)
					show_line(c, &lines[i]);
				return;
			}
			show_span(c, l->start, lines[end].end);
			if (type == '?')
				branch(c, &in, l, end - i);
			else if (type == '@')
				loop(c, &in, l, end - i);
			else if (c->out)
				mistake(c, l, "functions and maps cannot be defined inside of a block");
			else if (type == '(')
				read_template(c, l, l + 1, end - i - 1);
			else
				read_map(c, l, l + 1, end - i - 1);
			i = end;
		} else if (is_stray(s)) {
			mistake(c, l, "nothing begins that this could belong to");
			show_line(c, l);
		} else {
			const char *name, *rest = NULL;
			Strings arguments = {0};
			const Item *called;
			if (starts(s, "!:>") && (rest = read_call(d, s + 3, &name, &arguments)) && !*skip(rest)) {
				if (enter_call(c, l, name, &arguments, &in, &called)) {
					in.made = true;
					show_span(c, l->start, l->end);
					walk(&in, called->lines.at, called->lines.count);
				} else {
					show_line(c, l);
				}
			} else if (!c->out) {
				scan(c, l);
			} else if ((s = fill(c, l, s, CALLS | DOLLARS)) && *(s = trimmed(d, s, strlen(s)))) {
				PUSH(d, c->out, (Line){.s = (char *)s, .line = line_of(c, l)});
			}
		}
	}
}

/* Data */

static AkutenValue *new_value(Akuten *d, AkutenType type) {
	AkutenValue *v = get(d, sizeof *v);
	v->type = type;
	return v;
}

static AkutenValue *add(AkutenValue *parent, const char *key, AkutenValue *v) {
	v->key = key;
	if (parent->last)
		parent->last->next = v;
	else
		parent->first = v;
	return parent->last = v;
}

static AkutenValue *add_new(Akuten *d, AkutenValue *parent, const char *key, AkutenType type) {
	return add(parent, key, new_value(d, type));
}

static void add_string(Akuten *d, AkutenValue *parent, const char *key, const char *text) {
	add_new(d, parent, key, AKUTEN_STRING)->text = text;
}

static void add_integer(Akuten *d, AkutenValue *parent, const char *key, long long number) {
	AkutenValue *v = add_new(d, parent, key, AKUTEN_INTEGER);
	v->integer = number;
	v->number = (double)number;
}

static AkutenValue *list_value(Akuten *d, const Strings *items) {
	AkutenValue *out = new_value(d, AKUTEN_ARRAY);
	for (size_t i = 0; i < items->count; i++)
		add_string(d, out, NULL, items->at[i]);
	return out;
}

const AkutenValue *akuten_get(const AkutenValue *object, const char *key) {
	if (!object || object->type != AKUTEN_OBJECT)
		return NULL;
	for (const AkutenValue *v = object->first; v; v = v->next)
		if (strcmp(v->key, key) == 0)
			return v;
	return NULL;
}

/* Schemas */

static bool is_type(const char *type, const char *name) { return strcmp(type, name) == 0; }

static AkutenValue *convert_one(Akuten *d, const Option *o, const char *name, const char *value) {
	AkutenValue *out = new_value(d, AKUTEN_STRING);
	const char *want = "a number";
	bool fits = true;
	out->text = value;
	if (is_type(o->type, "text"))
		return out;
	if (strchr(o->type, '|')) {
		Strings words = split(d, o->type, '|');
		out->text = NULL;
		for (size_t i = 0; i < words.count; i++)
			if (strcasecmp(words.at[i], value) == 0)
				out->text = words.at[i];
		fits = out->text;
		want = join(d, &words, " or ");
	} else if (is_type(o->type, "switch")) {
		int on = to_switch(value);
		out->type = AKUTEN_BOOLEAN;
		out->integer = on;
		fits = on >= 0;
		want = "on or off";
	} else if (is_type(o->type, "color")) {
		size_t digits = *value == '#' ? strspn(value + 1, "0123456789abcdefABCDEF") : 0;
		fits = (digits == 6 || digits == 8) && !value[1 + digits];
		want = "a color such as #ff2a54";
	} else if (is_type(o->type, "integer")) {
		out->type = AKUTEN_INTEGER;
		fits = to_integer(value, &out->integer);
		out->number = (double)out->integer;
		want = "a whole number";
	} else {
		out->type = AKUTEN_NUMBER;
		fits = to_number(value, &out->number);
	}
	if (o->has_min)
		want = format(d, "%s from %g", want, o->min);
	if (o->has_max)
		want = format(d, "%s up to %g", want, o->max);
	if (!fits || (o->has_min && out->number < o->min) || (o->has_max && out->number > o->max))
		return fail(d, "%s needs %s, not \"%s\"", name, want, value);
	return out;
}

static AkutenValue *convert_list(Akuten *d, const Option *o, const char *name, const Strings *items) {
	AkutenValue *out = new_value(d, AKUTEN_ARRAY), *item;
	for (size_t i = 0; i < items->count; i++) {
		if (!(item = convert_one(d, o, name, items->at[i])))
			return NULL;
		add(out, NULL, item);
	}
	return out;
}

static AkutenValue *convert(Akuten *d, const Option *o, const char *name, const char *value) {
	Strings items = {0};
	if (!o->is_list)
		return convert_one(d, o, name, trimmed(d, value, strlen(value)));
	items = split(d, value, ',');
	return convert_list(d, o, name, &items);
}

/* "integer, min=1, default=5". The default comes last, as it may contain commas. */
static bool read_option(Akuten *d, const char *name, const char *text) {
	static const char *types[] = {"text", "switch", "integer", "number", "color"};
	Option o = {.name = name, .type = "text"};
	const char *head = text, *fallback = NULL;
	for (const char *s = text; s && !fallback; s = strchr(s, ',')) {
		const char *word = skip(s + (*s == ','));
		if (starts(word, "default") && *skip(word + 7) == '=') {
			head = copy(d, text, (size_t)(s - text));
			fallback = skip(word + 7) + 1;
		}
		s = word; /* after the comma */
	}
	Strings parts = split(d, head, ',');
	if (parts.count) {
		o.type = parts.at[0];
		o.is_list = strcmp(o.type, "list") == 0 || starts(o.type, "list of ");
		if (o.is_list)
			o.type = o.type[4] ? skip(o.type + 8) : "text";
	}
	bool known = parts.count && split(d, o.type, '|').count >= 2;
	for (size_t i = 0; parts.count && i < LENGTH(types); i++)
		known = known || is_type(o.type, types[i]);
	if (!known)
		return fail(d, "%s: unknown type \"%s\"", name, parts.count ? parts.at[0] : "");
	for (size_t i = 1; i < parts.count; i++) {
		const char *part = parts.at[i], *equals = strchr(part, '=');
		const char *key = trimmed(d, part, equals ? (size_t)(equals - part) : strlen(part));
		bool is_min = strcmp(key, "min") == 0, numeric = is_type(o.type, "integer") || is_type(o.type, "number");
		if (strcmp(part, "required") == 0) {
			o.required = true;
		} else if (equals && numeric && (is_min || strcmp(key, "max") == 0)) {
			if (!to_number(skip(equals + 1), is_min ? &o.min : &o.max))
				return fail(d, "%s of %s needs a number, not \"%s\"", key, name, skip(equals + 1));
			*(is_min ? &o.has_min : &o.has_max) = true;
		} else {
			return fail(d, "%s: unknown rule \"%s\"", name, part);
		}
	}
	if ((fallback || o.required) && strchr(name, '*'))
		return fail(d, "%s stands for many options, it cannot be required or have a default", name);
	if (fallback && o.required)
		return fail(d, "%s is required, so its default is never used", name);
	if (fallback && !(o.fallback = convert(d, &o, format(d, "the default of %s", name), fallback)))
		return false;
	PUSH(d, &d->options, o);
	return true;
}

static bool read_rule(Akuten *d, const Item *block, const char *line) {
	const char *name, *value;
	if (!read_entry(d, line, &name, &value) || !(name = expand(d, name, 0, NULL, NULL)) ||
		!(value = expand(d, value, 0, NULL, NULL)))
		return false;
	if (strcmp(block->kind, "options") == 0) {
		size_t length = name_length(name);
		bool pattern = length && name[length - 1] == '.' && strcmp(name + length, "*") == 0;
		if (!length || (name[length] && !pattern) || strcmp(name, "include") == 0)
			return fail(d, "\"%s\" cannot be the name of an option", name);
		return read_option(d, name, value);
	}
	int form = strcmp(value, "entries") == 0 ? ENTRIES : strcmp(value, "lines") == 0 ? LINES : strcmp(value, "text") == 0 ? TEXT : 0;
	if (!form)
		return fail(d, "%s needs entries or lines or text, not \"%s\"", name, value);
	PUSH(d, &d->kinds, (Kind){name, form});
	return true;
}

static Akuten *new_document(const char *file, const AkutenOptions *options);

static const char *message(Akuten *d, const Error *e) { return format(d, "%s:%d: %s", e->file, e->line, e->text); }

static void read_document(Akuten *d, const char *text) {
	char *real = realpath(d->file, NULL);
	Files files = {real ? copy(d, real, strlen(real)) : d->file, NULL};
	free(real);
	d->text = text;
	d->length = strlen(text);
	Context c = {.d = d, .file = d->file, .files = &files, .shown = true};
	Lines lines = lines_of(d, text);
	walk(&c, lines.at, lines.count);
}

static Akuten *load_schema(const char *path, char **why) {
	Akuten *d = new_document(path, NULL);
	Akuten *rules = d->schema = new_document("", NULL);
	PUSH(rules, &rules->kinds, (Kind){"options", ENTRIES});
	PUSH(rules, &rules->kinds, (Kind){"kinds", ENTRIES});
	const char *text = read_file(d, path);
	if (text)
		read_document(d, text);
	for (size_t i = 0; text && i < d->items.count; i++) {
		const Item *it = d->items.at[i];
		if (it->replaced)
			continue;
		if (it->type == FUNCTION)
			report(d, it->file, it->line, format(d, "expected a block of the kind options or kinds, not \"%s\"", it->kind));
		for (size_t j = 0; it->type == BLOCK && j < it->lines.count; j++)
			if (!read_rule(d, it, it->lines.at[j].s))
				report(d, it->file, it->lines.at[j].line, d->why);
	}
	if (text && !d->errors.count)
		return d;
	if (why) {
		Buffer all = buffer(d);
		puts_to(&all, text ? "mistakes in the schema:" : d->why);
		for (size_t i = 0; i < d->errors.count; i++)
			puts_to(&all, format(d, "\n%s", message(d, &d->errors.at[i])));
		*why = strdup(all.s);
	}
	akuten_free(d);
	return NULL;
}

/* The option of this name, or the longest pattern such as "env.*" that covers it */
static const Option *option_of(const Akuten *schema, const char *name) {
	const Option *out = NULL;
	size_t longest = 0;
	for (size_t i = 0; schema && i < schema->options.count; i++) {
		const Option *o = &schema->options.at[i];
		size_t length = strlen(o->name);
		if (strcmp(o->name, name) == 0)
			out = o, longest = SIZE_MAX;
		else if (o->name[length - 1] == '*' && length > longest && strncmp(o->name, name, length - 1) == 0 && name[length - 1])
			out = o, longest = length;
	}
	return out;
}

/* The map that a variable belongs to. Maps are data of the author, unless the program has options in them. */
static const Item *map_of(const Akuten *d, const char *name) {
	for (size_t length = strlen(name); length--;) {
		const Item *it = name[length] == '.' ? find(d, VAR, name, length) : NULL;
		if (it && it->type == MAP)
			return it;
	}
	return NULL;
}

static bool is_own_map(const Akuten *d, const Item *map) {
	size_t length = strlen(map->name);
	if (d->schema && strchr(map->name, '.'))
		return false;
	for (size_t i = 0; d->schema && i < d->schema->options.count; i++) {
		const char *option = d->schema->options.at[i].name;
		if (strncmp(option, map->name, length) == 0 && option[length] == '.')
			return false;
	}
	return true;
}

static AkutenValue *block_value(Akuten *d, const Item *it) {
	AkutenValue *out = new_value(d, AKUTEN_OBJECT);
	unsigned flags = d->run ? 0 : KEEP; /* the program can run functions later */
	int form = format_of(d, it->kind);
	add_string(d, out, "kind", it->kind);
	add_string(d, out, "file", it->file);
	add_integer(d, out, "line", it->line);
	if (form == TEXT) {
		add_string(d, out, "text", it->value);
		return out;
	}
	AkutenValue *rows = add_new(d, out, form == ENTRIES ? "entries" : "lines", AKUTEN_ARRAY);
	for (size_t i = 0; i < it->lines.count; i++) {
		const Line *l = &it->lines.at[i];
		const char *key = NULL, *value = l->s;
		if ((form == ENTRIES && (!read_entry(d, l->s, &key, &value) || !(key = expand(d, key, flags, NULL, NULL)))) ||
			!(value = expand(d, value, flags, NULL, NULL))) {
			report(d, it->file, l->line, d->why);
			continue;
		}
		AkutenValue *row = add_new(d, rows, NULL, AKUTEN_OBJECT);
		add_integer(d, row, "line", l->line);
		if (key)
			add_string(d, row, "key", key);
		add_string(d, row, key ? "value" : "text", value);
	}
	return out;
}

static AkutenValue *errors_value(Akuten *d) {
	AkutenValue *out = new_value(d, AKUTEN_ARRAY);
	for (size_t i = 0; i < d->errors.count; i++) {
		AkutenValue *e = add_new(d, out, NULL, AKUTEN_OBJECT);
		add_string(d, e, "file", d->errors.at[i].file);
		add_integer(d, e, "line", d->errors.at[i].line);
		add_string(d, e, "message", d->errors.at[i].text);
	}
	return out;
}

static void make_root(Akuten *d) {
	AkutenValue *root = d->root = new_value(d, AKUTEN_OBJECT);
	AkutenValue *options = add_new(d, root, "options", AKUTEN_OBJECT), *vars = add_new(d, root, "vars", AKUTEN_OBJECT);
	AkutenValue *lists = add_new(d, root, "lists", AKUTEN_OBJECT), *maps = add_new(d, root, "maps", AKUTEN_OBJECT);
	AkutenValue *functions = add_new(d, root, "functions", AKUTEN_OBJECT);
	AkutenValue *blocks = add_new(d, root, "blocks", AKUTEN_OBJECT);

	for (size_t i = 0; i < d->items.count; i++)
		if (!d->items.at[i]->replaced && d->items.at[i]->type == MAP && is_own_map(d, d->items.at[i]))
			add_new(d, maps, d->items.at[i]->name, AKUTEN_OBJECT);

	for (size_t i = 0; i < d->items.count; i++) {
		const Item *it = d->items.at[i];
		d->why = NULL;
		if (it->replaced || it->type == MAP || it->type >= BLOCK)
			continue;
		if (it->type == FUNCTION) {
			AkutenValue *f = add_new(d, functions, it->name, AKUTEN_OBJECT);
			add_string(d, f, "language", it->kind);
			add_string(d, f, "body", it->value);
			if (d->schema && !program_of(it->kind) && !is_installed(d, it->kind))
				report(d, it->file, it->line, format(d, "unknown kind of block \"%s\"", it->kind));
			continue;
		}
		const Option *option = option_of(d->schema, it->name);
		const Item *map = map_of(d, it->name);
		Strings items = {0};
		const char *text = NULL;
		AkutenValue *value = NULL;
		if (!option && d->schema && strchr(it->name, '.') && !(map && is_own_map(d, map))) {
			report(d, it->file, it->line, format(d, "unknown option %s", it->name));
			continue;
		}
		bool as_list = it->type == LIST && (!option || option->is_list);
		if (as_list ? !items_of(d, it, 0, NULL, &items) : !(text = value_of(d, it, 0, NULL))) {
			report(d, it->file, it->line, d->why);
			continue;
		}
		if (option) {
			value = as_list ? convert_list(d, option, it->name, &items) : convert(d, option, it->name, text);
			if (value)
				add(options, it->name, value);
			else
				report(d, it->file, it->line, d->why);
			continue;
		}
		if (as_list) {
			value = list_value(d, &items);
		} else {
			value = new_value(d, AKUTEN_STRING);
			value->text = text;
		}
		if (map && is_own_map(d, map))
			add((AkutenValue *)akuten_get(maps, map->name), it->name + strlen(map->name) + 1, value);
		else
			add(it->type == LIST ? lists : vars, it->name, value);
	}
	for (size_t i = 0; d->schema && i < d->schema->options.count; i++) {
		const Option *o = &d->schema->options.at[i];
		if (o->required && !find(d, VAR, o->name, strlen(o->name))) {
			report(d, d->file, 1, format(d, "%s is missing", o->name));
		} else if (o->fallback && !akuten_get(options, o->name)) {
			AkutenValue *value = new_value(d, o->fallback->type);
			*value = *o->fallback;
			value->next = NULL;
			add(options, o->name, value);
		}
	}
	for (size_t i = 0; i < d->items.count; i++)
		if (!d->items.at[i]->replaced && d->items.at[i]->type == BLOCK)
			add(blocks, d->items.at[i]->name, block_value(d, d->items.at[i]));
	add(root, "errors", errors_value(d));
}

/* What programs use. Numbers have to be read and written the same everywhere, whatever the locale of the program. */

static locale_t enter(locale_t *old) {
	locale_t c = newlocale(LC_ALL_MASK, "C", (locale_t)0);
	*old = c ? uselocale(c) : (locale_t)0;
	return c;
}

static void leave(locale_t c, locale_t old) {
	if (c) {
		uselocale(old);
		freelocale(c);
	}
}

static Akuten *new_document(const char *file, const AkutenOptions *options) {
	Akuten *d = calloc(1, sizeof *d);
	if (!d)
		abort();
	d->file = copy(d, file, strlen(file));
	d->run = options && options->run;
	d->timeout = options && options->timeout > 0 ? options->timeout : DEFAULT_TIMEOUT;
	d->changes = 1;
	return d;
}

static Akuten *load(const char *text, size_t length, const char *file, const AkutenOptions *options, char **why) {
	locale_t old, c = enter(&old);
	Akuten *d = new_document(file, options);
	const char *cleaned = text ? clean(d, text, length) : read_file(d, file);
	if (why)
		*why = NULL;
	if (!cleaned && why)
		*why = strdup(d->why);
	bool fine = cleaned && (!options || !options->schema || (d->schema = load_schema(options->schema, why)));
	if (fine) {
		read_document(d, cleaned);
	} else {
		akuten_free(d);
		d = NULL;
	}
	leave(c, old);
	return d;
}

Akuten *akuten_load(const char *path, const AkutenOptions *options, char **why) { return load(NULL, 0, path, options, why); }

Akuten *akuten_loads(const char *text, size_t length, const char *file, const AkutenOptions *options, char **why) {
	return load(text, length, file, options, why);
}

void akuten_free(Akuten *file) {
	if (!file)
		return;
	akuten_free(file->schema);
	for (Chunk *chunk = file->chunks, *next; chunk; chunk = next) {
		next = chunk->next;
		free(chunk);
	}
	free(file);
}

const AkutenValue *akuten_root(Akuten *file) {
	if (!file->root) {
		locale_t old, c = enter(&old);
		make_root(file);
		leave(c, old);
	}
	return file->root;
}

/* The text of the pieces that belong to a span. at is the first of them. */
static const char *span_text(Akuten *d, size_t span, size_t *at) {
	Buffer out = buffer(d);
	for (; *at < d->pieces.count && d->pieces.at[*at].span == span; ++*at) {
		const Piece *p = &d->pieces.at[*at];
		const char *text = p->text;
		if (p->name && text) {
			text = expand(d, text, 0, &(Stack){p->name, NULL, 1}, NULL);
		} else if (p->name) {
			const Item *it = find(d, VAR, p->name, strlen(p->name));
			text = it ? value_of(d, it, 0, NULL) : NULL;
		}
		puts_to(&out, text ? text : "Error");
	}
	return out.s;
}

static size_t characters(const char *s, size_t length) {
	size_t out = 0;
	for (size_t i = 0; i < length; i++)
		out += ((unsigned char)s[i] & 0xc0) != 0x80;
	return out;
}

const AkutenValue *akuten_spans(Akuten *d) {
	AkutenValue *out = new_value(d, AKUTEN_OBJECT), *spans = add_new(d, out, "spans", AKUTEN_ARRAY);
	size_t piece = 0, at = 0, count = 0;
	d->rendering = true;
	for (size_t i = 0; i < d->spans.count; i++) {
		const Span *s = &d->spans.at[i];
		AkutenValue *v = add_new(d, spans, NULL, AKUTEN_OBJECT);
		count += characters(d->text + at, s->start - at);
		add_integer(d, v, "start", (long long)count);
		count += characters(d->text + s->start, s->end - s->start);
		add_integer(d, v, "end", (long long)count);
		add_string(d, v, "text", span_text(d, i, &piece));
		at = s->end;
	}
	d->rendering = false;
	add_new(d, out, "needs_run", AKUTEN_BOOLEAN)->integer = d->needs_run;
	return out;
}

char *akuten_render(Akuten *d) {
	Buffer out = buffer(d);
	size_t piece = 0, at = 0;
	d->rendering = true;
	for (size_t i = 0; i < d->spans.count; i++) {
		put(&out, d->text + at, d->spans.at[i].start - at);
		puts_to(&out, span_text(d, i, &piece));
		at = d->spans.at[i].end;
	}
	d->rendering = false;
	put(&out, d->text + at, d->length - at);
	return strdup(out.s);
}

static void write_string(Buffer *b, const char *s) {
	puts_to(b, "\"");
	for (; *s; s++) {
		char code[8];
		if (*s == '"' || *s == '\\')
			snprintf(code, sizeof code, "\\%c", *s);
		else if (*s == '\n')
			strcpy(code, "\\n");
		else if (*s == '\t')
			strcpy(code, "\\t");
		else if ((unsigned char)*s < 0x20)
			snprintf(code, sizeof code, "\\u%04x", (unsigned)*s);
		else
			snprintf(code, sizeof code, "%c", *s);
		puts_to(b, code);
	}
	puts_to(b, "\"");
}

static void write_number(Buffer *b, double number) {
	char text[40];
	for (int digits = 15; digits <= 17; digits++) {
		snprintf(text, sizeof text, "%.*g", digits, number);
		if (strtod(text, NULL) == number)
			break;
	}
	puts_to(b, text);
	if (!strpbrk(text, ".e"))
		puts_to(b, ".0");
}

static void write_value(Buffer *b, const AkutenValue *v, int indent) {
	bool object = v->type == AKUTEN_OBJECT;
	char number[24];
	switch (v->type) {
	case AKUTEN_STRING:
		write_string(b, v->text);
		return;
	case AKUTEN_BOOLEAN:
		puts_to(b, v->integer ? "true" : "false");
		return;
	case AKUTEN_INTEGER:
		snprintf(number, sizeof number, "%lld", v->integer);
		puts_to(b, number);
		return;
	case AKUTEN_NUMBER:
		write_number(b, v->number);
		return;
	default:
		break;
	}
	puts_to(b, object ? "{" : "[");
	for (const AkutenValue *in = v->first; in; in = in->next) {
		puts_to(b, "\n");
		for (int i = 0; i <= indent; i++)
			puts_to(b, "  ");
		if (object) {
			write_string(b, in->key);
			puts_to(b, ": ");
		}
		write_value(b, in, indent + 1);
		if (in->next)
			puts_to(b, ",");
	}
	if (v->first) {
		puts_to(b, "\n");
		for (int i = 0; i < indent; i++)
			puts_to(b, "  ");
	}
	puts_to(b, object ? "}" : "]");
}

char *akuten_json(const AkutenValue *value) {
	locale_t old, c = enter(&old);
	Akuten *d = new_document("", NULL); /* for its memory */
	Buffer out = buffer(d);
	write_value(&out, value, 0);
	char *text = strdup(out.s);
	akuten_free(d);
	leave(c, old);
	return text;
}
