#ifndef TTRIGRAMS_INT_H
#define TTRIGRAMS_INT_H

#include "ttrigrams.h"

typedef enum { TTRIGRAMS_BYTE, TTRIGRAMS_CODEPOINT } ttrigrams_unit;
/* A borrowed sequence of unsigned bytes or Tcl 9 Unicode scalars (int). */
typedef struct { const void *data; size_t length; } ttrigrams_text;

int ttrigrams_valid_codepoints(const int *text, size_t length, size_t byte_limit);
ttrigrams_unit ttrigrams_index_unit(const ttrigrams *index);
ttrigrams *ttrigrams_build(ttrigrams_unit unit, const ttrigrams_text *texts, size_t count);
ttrigrams *ttrigrams_load_index(const void *bytes, size_t length, int allow_codepoints);
int ttrigrams_find(const ttrigrams *index, ttrigrams_text query, int max_distance,
                   ttrigrams_visitor visitor, void *context);

#endif
