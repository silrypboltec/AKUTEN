/* SPDX-License-Identifier: GPL-3.0-or-later
 * The akuten command. All of the language is in akuten.c. */
#define _GNU_SOURCE
#define _DARWIN_C_SOURCE
#include "akuten.h"

#include <errno.h>
#include <getopt.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#define environ (*_NSGetEnviron())
#else
extern char **environ;
#endif

static const char usage[] =
	"usage: akuten [--run] [--images | --no-images] [FILE]\n"
	"       akuten --json [--schema SCHEMA] [--run] [FILE]\n"
	"       akuten --check [--schema SCHEMA] [--run] [FILE]\n"
	"\n"
	"Shows an .AKUTEN file with its values in place, or reads it as data. Without FILE, or with -, it reads standard input.\n"
	"\n"
	"  --json            print the definitions as JSON. The exit status is 1 if there are mistakes\n"
	"  --check           only report mistakes. The exit status is 1 if there are any\n"
	"  --schema SCHEMA   with --json or --check: the options and blocks that the file may have\n"
	"  --run             run functions. They can run any command: only for files you trust\n"
	"  --timeout SECONDS how long a function may take, 10 by default\n"
	"  --spans           for editors: print what to show instead of which part of the text, as JSON\n"
	"  --[no-]images     draw local images with chafa or kitty's icat. Default: only in a terminal\n"
	"  --version, --help\n";

static bool has_program(const char *name) {
	const char *path = getenv("PATH");
	char file[4096];
	while (path && *path) {
		size_t length = strcspn(path, ":");
		snprintf(file, sizeof file, "%.*s/%s", (int)length, path, name);
		if (length && access(file, X_OK) == 0)
			return true;
		path += length + (path[length] == ':');
	}
	return false;
}

static bool draw(char *path) {
	struct winsize size = {0};
	char room[32];
	pid_t pid;
	ioctl(STDOUT_FILENO, TIOCGWINSZ, &size);
	int columns = size.ws_col ? size.ws_col : 80, rows = size.ws_row ? size.ws_row / 2 : 12;
	snprintf(room, sizeof room, "%dx%d", columns, rows > 10 ? rows : 10);
	char *chafa[] = {"chafa", "-s", room, path, NULL}, *kitten[] = {"kitten", "icat", "--align", "left", path, NULL};
	/* chafa picks kitty, iterm, sixel or text blocks by itself */
	char **command = has_program("chafa") ? chafa : has_program("kitten") && getenv("KITTY_WINDOW_ID") ? kitten : NULL;
	fflush(stdout);
	if (!command || posix_spawnp(&pid, command[0], NULL, NULL, command, environ) != 0)
		return false;
	waitpid(pid, NULL, 0);
	return true;
}

/* The path of the image ![alt](path) at s, and what follows it */
static char *image(const char *s, const char *folder, const char **after) {
	size_t alt = strcspn(s + 2, "]\n");
	const char *path = s + 2 + alt + 2;
	if (strncmp(s, "![", 2) != 0 || strncmp(s + 2 + alt, "](", 2) != 0)
		return NULL;
	size_t length = strcspn(path, ")\n");
	if (!length || path[length] != ')')
		return NULL;
	size_t room = strlen(folder) + length + 2;
	char *out = malloc(room);
	if (!out)
		abort();
	snprintf(out, room, "%s%.*s", *path == '/' ? "" : folder, (int)length, path);
	*after = path + length + 1;
	if (strstr(out, "://") || access(out, R_OK) != 0) {
		free(out);
		return NULL;
	}
	return out;
}

/* Each image is drawn under its line */
static void print_with_images(const char *text, const char *file) {
	const char *slash = strrchr(file, '/');
	char *folder = slash ? strndup(file, (size_t)(slash - file) + 1) : strdup("");
	bool fence = false;
	while (*text) {
		size_t length = strcspn(text, "\n");
		char *line = strndup(text, length), *paths[16];
		size_t count = 0;
		fence = fence != (strncmp(line, "```", 3) == 0);
		for (const char *s = line; *s;) {
			const char *after;
			if (!fence && count < 16 && (paths[count] = image(s, folder, &after))) {
				count++;
				s = after;
			} else {
				putchar(*s++);
			}
		}
		if (text[length])
			putchar('\n');
		for (size_t i = 0; i < count; i++) {
			if (!draw(paths[i]))
				printf("%s\n", paths[i]);
			free(paths[i]);
		}
		free(line);
		text += length + (text[length] == '\n');
	}
	free(folder);
}

static char *read_input(size_t *length) {
	size_t room = 65536;
	char *text = malloc(room);
	*length = 0;
	for (size_t got; text && (got = fread(text + *length, 1, room - *length, stdin)) > 0;) {
		*length += got;
		if (*length == room)
			text = realloc(text, room *= 2);
	}
	if (!text)
		abort();
	return text;
}

int main(int argc, char **argv) {
	enum { JSON = 1, CHECK, SPANS, RENDER, SCHEMA, RUN, TIMEOUT, IMAGES, NO_IMAGES, VERSION, HELP };
	static const struct option names[] = {
		{"json", no_argument, NULL, JSON},		{"check", no_argument, NULL, CHECK},
		{"spans", no_argument, NULL, SPANS},	{"schema", required_argument, NULL, SCHEMA},
		{"run", no_argument, NULL, RUN},		{"timeout", required_argument, NULL, TIMEOUT},
		{"images", no_argument, NULL, IMAGES},	{"no-images", no_argument, NULL, NO_IMAGES},
		{"version", no_argument, NULL, VERSION}, {"help", no_argument, NULL, HELP},
		{0}};
	AkutenOptions options = {0};
	int mode = RENDER, option;
	bool images = isatty(STDOUT_FILENO);
	char *end;

	while ((option = getopt_long(argc, argv, "h", names, NULL)) != -1) {
		switch (option) {
		case JSON:
		case CHECK:
		case SPANS:
			mode = option;
			break;
		case SCHEMA:
			options.schema = optarg;
			break;
		case RUN:
			options.run = true;
			break;
		case TIMEOUT:
			options.timeout = strtod(optarg, &end);
			if (*end || !(options.timeout > 0)) {
				fprintf(stderr, "akuten: --timeout needs a number of seconds\n");
				return 2;
			}
			break;
		case IMAGES:
		case NO_IMAGES:
			images = option == IMAGES;
			break;
		case VERSION:
			puts("akuten " AKUTEN_VERSION);
			return 0;
		case HELP:
		case 'h':
			fputs(usage, stdout);
			return 0;
		default:
			fputs(usage, stderr);
			return 2;
		}
	}
	if (argc - optind > 1 || (options.schema && mode != JSON && mode != CHECK)) {
		fputs(argc - optind > 1 ? "akuten: only one file at a time\n" : "akuten: --schema needs --json or --check\n", stderr);
		return 2;
	}

	const char *file = optind < argc ? argv[optind] : "-";
	char *why, *text = NULL;
	Akuten *document;
	if (strcmp(file, "-") == 0) {
		size_t length;
		text = read_input(&length);
		document = akuten_loads(text, length, file, &options, &why);
		free(text);
	} else {
		document = akuten_load(file, &options, &why);
	}
	if (!document) {
		fprintf(stderr, "akuten: %s\n", why);
		free(why);
		return 1;
	}

	if (mode == RENDER) {
		text = akuten_render(document);
		if (images)
			print_with_images(text, file);
		else
			fputs(text, stdout);
	} else if (mode != CHECK) {
		text = akuten_json(mode == JSON ? akuten_root(document) : akuten_spans(document));
		puts(text);
	} else {
		text = NULL;
	}
	free(text);
	if (fflush(stdout) != 0) {
		fprintf(stderr, "akuten: cannot write: %s\n", strerror(errno));
		return 1;
	}

	bool mistakes = false;
	const AkutenValue *errors = mode == SPANS ? NULL : akuten_get(akuten_root(document), "errors");
	for (const AkutenValue *e = errors ? errors->first : NULL; e; e = e->next, mistakes = true)
		fprintf(stderr, "%s:%lld: %s\n", akuten_get(e, "file")->text, akuten_get(e, "line")->integer,
				akuten_get(e, "message")->text);
	akuten_free(document);
	return mistakes && mode != RENDER;
}
