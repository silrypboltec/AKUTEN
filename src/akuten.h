/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Akuma Tenshi (.AKUTEN): reads documents as data, and renders them. SPEC.md describes the language.
 *
 *   char *why;
 *   Akuten *file = akuten_load("config.AKUTEN", &(AkutenOptions){.schema = "schema.AKUTEN"}, &why);
 *   const AkutenValue *height = akuten_get(akuten_get(akuten_root(file), "options"), "bar.height");
 *   printf("%lld\n", height->integer);
 *   akuten_free(file);
 *
 * Only POSIX is needed. Without memory, the program is aborted.
 */
#ifndef AKUTEN_H
#define AKUTEN_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AKUTEN_VERSION "0.7.0"

typedef struct Akuten Akuten;

typedef struct {
	const char *schema; /* path of a schema, or NULL */
	bool run;			/* let functions run. They can run any command: only for files that the user trusts */
	double timeout;		/* seconds that a function may take, 0 for the default of 10 */
} AkutenOptions;

typedef enum { AKUTEN_STRING, AKUTEN_INTEGER, AKUTEN_NUMBER, AKUTEN_BOOLEAN, AKUTEN_ARRAY, AKUTEN_OBJECT } AkutenType;

/* Data as in JSON. It belongs to the Akuten that it came from. */
typedef struct AkutenValue {
	AkutenType type;
	const char *key;			/* inside of an object */
	const char *text;			/* string */
	long long integer;			/* integer, and 0 or 1 for a boolean */
	double number;				/* number and integer */
	struct AkutenValue *first;	/* array and object: what is in it */
	struct AkutenValue *next;	/* its neighbour there */
	struct AkutenValue *last;
} AkutenValue;

/* Reads a file, or text. Paths in the text are relative to the folder of file, which is also its name in messages.
 * options can be NULL. Returns NULL if the file or schema cannot be read, or the schema has mistakes. why is the
 * reason then, to be freed, if it is not NULL. Mistakes in the file itself are in "errors" of the root. */
Akuten *akuten_load(const char *path, const AkutenOptions *options, char **why);
Akuten *akuten_loads(const char *text, size_t length, const char *file, const AkutenOptions *options, char **why);
void akuten_free(Akuten *file);

/* The whole file as data, as described under "JSON" in SPEC.md */
const AkutenValue *akuten_root(Akuten *file);

/* The member of an object, or NULL. object can be NULL too. */
const AkutenValue *akuten_get(const AkutenValue *object, const char *key);

/* The document as text with the values in place, to be freed */
char *akuten_render(Akuten *file);

/* The same for editors: an object with "spans", the parts of the text to be replaced, as objects of "start", "end"
 * (in characters) and "text", and "needs_run", whether functions were needed that did not run */
const AkutenValue *akuten_spans(Akuten *file);

/* As JSON, to be freed */
char *akuten_json(const AkutenValue *value);

#ifdef __cplusplus
}
#endif
#endif
