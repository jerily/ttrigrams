#include "ttrigramsInt.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t gram; size_t document; } posting;
typedef struct { void *data; size_t length; } document;
struct ttrigrams {
    ttrigrams_unit unit;
    document *documents;
    size_t count;
    posting *postings;
    size_t posting_count;
};

static size_t bounded_length(const char *text, size_t limit) {
    if (!text) { return SIZE_MAX; }
    for (size_t i = 0; i <= limit; ++i) {
        if (!text[i]) { return i; }
    }
    return SIZE_MAX;
}

static int compare_grams(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static int compare_postings(const void *a, const void *b) {
    const posting *x = a, *y = b;
    if (x->gram != y->gram) { return (x->gram > y->gram) - (x->gram < y->gram); }
    return (x->document > y->document) - (x->document < y->document);
}

enum { BYTE_BITS = 8, CODEPOINT_BITS = 21 };

static uint32_t unit_at(ttrigrams_unit unit, const void *text, size_t i) {
    if (unit == TTRIGRAMS_BYTE) { return ((const unsigned char *)text)[i]; }
    return (uint32_t)((const int *)text)[i];
}

static size_t unique_grams(ttrigrams_unit unit, const void *text, size_t length, uint64_t *grams) {
    if (length < 3) { return 0; }
    unsigned bits = unit == TTRIGRAMS_BYTE ? BYTE_BITS : CODEPOINT_BITS;
    size_t count = length - 2;
    for (size_t i = 0; i < count; ++i) {
        uint64_t first = unit_at(unit, text, i), second = unit_at(unit, text, i + 1);
        grams[i] = (first << (2 * bits)) | (second << bits) | unit_at(unit, text, i + 2);
    }
    qsort(grams, count, sizeof(*grams), compare_grams);
    size_t unique = 1;
    for (size_t i = 1; i < count; ++i) {
        if (grams[i] != grams[unique - 1]) { grams[unique++] = grams[i]; }
    }
    return unique;
}

void ttrigrams_destroy(ttrigrams *index) {
    if (!index) { return; }
    for (size_t i = 0; i < index->count; ++i) { free(index->documents[i].data); }
    free(index->documents);
    free(index->postings);
    free(index);
}

static ttrigrams *new_index(ttrigrams_unit unit, size_t count) {
    if (count > SIZE_MAX / sizeof(document)) { return NULL; }
    ttrigrams *index = calloc(1, sizeof(*index));
    if (!index) { return NULL; }
    index->documents = count ? calloc(count, sizeof(document)) : NULL;
    if (count && !index->documents) { free(index); return NULL; }
    index->unit = unit;
    index->count = count;
    return index;
}

static size_t unit_size(ttrigrams_unit unit) {
    return unit == TTRIGRAMS_BYTE ? 1 : sizeof(int);
}

ttrigrams *ttrigrams_build(ttrigrams_unit unit, const ttrigrams_text *texts, size_t count) {
    if (!texts && count) { return NULL; }
    ttrigrams *index = new_index(unit, count);
    if (!index) { return NULL; }
    size_t capacity = 0;
    for (size_t i = 0; i < count; ++i) {
        size_t length = texts[i].length;
        if (length > TTRIGRAMS_MAX_TEXT_LENGTH ||
            (length >= 3 && capacity > SIZE_MAX / sizeof(posting) - (length - 2))) {
            ttrigrams_destroy(index);
            return NULL;
        }
        document *doc = &index->documents[i];
        doc->length = length;
        doc->data = calloc(length + 1, unit_size(unit));
        if (!doc->data) { ttrigrams_destroy(index); return NULL; }
        if (length) { memcpy(doc->data, texts[i].data, length * unit_size(unit)); }
        if (length >= 3) { capacity += length - 2; }
    }
    index->postings = capacity ? malloc(capacity * sizeof(posting)) : NULL;
    if (capacity && !index->postings) { ttrigrams_destroy(index); return NULL; }
    uint64_t grams[TTRIGRAMS_MAX_TEXT_LENGTH];
    for (size_t i = 0; i < count; ++i) {
        const document *doc = &index->documents[i];
        size_t total = unique_grams(unit, doc->data, doc->length, grams);
        for (size_t j = 0; j < total; ++j) {
            index->postings[index->posting_count++] = (posting){grams[j], i};
        }
    }
    if (index->posting_count) {
        qsort(index->postings, index->posting_count, sizeof(posting), compare_postings);
    }
    return index;
}

ttrigrams *ttrigrams_create(const char *const *texts, size_t count) {
    if ((!texts && count) || count > SIZE_MAX / sizeof(ttrigrams_text)) { return NULL; }
    ttrigrams_text *views = count ? malloc(count * sizeof(*views)) : NULL;
    if (count && !views) { return NULL; }
    for (size_t i = 0; i < count; ++i) {
        size_t length = bounded_length(texts[i], TTRIGRAMS_MAX_TEXT_LENGTH);
        if (length == SIZE_MAX) { free(views); return NULL; }
        views[i] = (ttrigrams_text){texts[i], length};
    }
    ttrigrams *index = ttrigrams_build(TTRIGRAMS_BYTE, views, count);
    free(views);
    return index;
}

static size_t first_posting(const ttrigrams *index, uint64_t gram) {
    size_t low = 0, high = index->posting_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (index->postings[middle].gram < gram) { low = middle + 1; }
        else { high = middle; }
    }
    return low;
}

static const unsigned char snapshot_magic[] = {'T', 'T', 'R', 'I', 'G', 0};
enum { BYTE_FORMAT = 1, CODEPOINT_FORMAT = 2, HEADER_SIZE = 16,
       BYTE_GRAM_SIZE = 3, CODEPOINT_GRAM_SIZE = 8, U32_SIZE = 4 };

static void write_be(unsigned char *out, size_t width, uint64_t value) {
    while (width) { out[--width] = (unsigned char)value; value >>= 8; }
}

static uint64_t read_be(const unsigned char *in, size_t width) {
    uint64_t value = 0;
    for (size_t i = 0; i < width; ++i) { value = (value << 8) | in[i]; }
    return value;
}

size_t ttrigrams_count(const ttrigrams *index) { return index ? index->count : 0; }
ttrigrams_unit ttrigrams_index_unit(const ttrigrams *index) { return index->unit; }

unsigned char *ttrigrams_serialize(const ttrigrams *index, size_t *length) {
    if (!length) { return NULL; }
    *length = 0;
    if (!index || index->count > UINT32_MAX || index->posting_count > UINT32_MAX) { return NULL; }
    int byte = index->unit == TTRIGRAMS_BYTE;
    size_t gram_size = byte ? BYTE_GRAM_SIZE : CODEPOINT_GRAM_SIZE;
    size_t record_size = gram_size + U32_SIZE;
    if (index->posting_count > (SIZE_MAX - HEADER_SIZE) / record_size) { return NULL; }
    size_t size = HEADER_SIZE + index->posting_count * record_size;
    for (size_t i = 0; i < index->count; ++i) {
        size_t doc_size = U32_SIZE + index->documents[i].length * (byte ? 1 : U32_SIZE);
        if (size > SIZE_MAX - doc_size) { return NULL; }
        size += doc_size;
    }
    unsigned char *bytes = malloc(size);
    if (!bytes) { return NULL; }
    memcpy(bytes, snapshot_magic, sizeof(snapshot_magic));
    bytes[6] = byte ? BYTE_FORMAT : CODEPOINT_FORMAT;
    bytes[7] = 0;
    write_be(bytes + 8, U32_SIZE, index->count);
    write_be(bytes + 12, U32_SIZE, index->posting_count);
    unsigned char *out = bytes + HEADER_SIZE;
    for (size_t i = 0; i < index->count; ++i) {
        const document *doc = &index->documents[i];
        write_be(out, U32_SIZE, doc->length);
        out += U32_SIZE;
        if (byte) {
            memcpy(out, doc->data, doc->length);
            out += doc->length;
        } else {
            const int *scalars = doc->data;
            for (size_t j = 0; j < doc->length; ++j, out += U32_SIZE) {
                write_be(out, U32_SIZE, scalars[j]);
            }
        }
    }
    for (size_t i = 0; i < index->posting_count; ++i, out += record_size) {
        write_be(out, gram_size, index->postings[i].gram);
        write_be(out + gram_size, U32_SIZE, index->postings[i].document);
    }
    *length = size;
    return bytes;
}

/* Return the UTF-8 width of a non-NUL scalar, or zero for an invalid value. */
static size_t scalar_width(uint32_t ch) {
    if (!ch || ch > 0x10ffff || (ch >= 0xd800 && ch <= 0xdfff)) { return 0; }
    if (ch <= 0x7f) { return 1; }
    if (ch <= 0x7ff) { return 2; }
    return ch <= 0xffff ? 3 : 4;
}

int ttrigrams_valid_codepoints(const int *text, size_t length, size_t byte_limit) {
    for (size_t i = 0; i < length; ++i) {
        size_t width = scalar_width((uint32_t)text[i]);
        if (!width || width > byte_limit) { return 0; }
        byte_limit -= width;
    }
    return 1;
}

static int valid_gram(ttrigrams_unit unit, uint64_t gram) {
    unsigned bits = unit == TTRIGRAMS_BYTE ? BYTE_BITS : CODEPOINT_BITS;
    uint32_t mask = (1u << bits) - 1;
    for (int i = 0; i < 3; ++i, gram >>= bits) {
        if (!scalar_width((uint32_t)gram & mask)) { return 0; }
    }
    return gram == 0;
}

/* V1 restores raw bytes. V2 restores the decoded scalars and their postings
 * directly, so loading a code-point index never has to build it again. */
ttrigrams *ttrigrams_load_index(const void *data, size_t length, int allow_codepoints) {
    const unsigned char *bytes = data;
    if (!bytes || length < HEADER_SIZE || memcmp(bytes, snapshot_magic, sizeof(snapshot_magic)) || bytes[7]) {
        return NULL;
    }
    int byte = bytes[6] == BYTE_FORMAT;
    if (!byte && (!allow_codepoints || bytes[6] != CODEPOINT_FORMAT)) { return NULL; }
    ttrigrams_unit unit = byte ? TTRIGRAMS_BYTE : TTRIGRAMS_CODEPOINT;
    size_t gram_size = byte ? BYTE_GRAM_SIZE : CODEPOINT_GRAM_SIZE;
    size_t record_size = gram_size + U32_SIZE;
    size_t count = (size_t)read_be(bytes + 8, U32_SIZE), posting_count = (size_t)read_be(bytes + 12, U32_SIZE);
    if (posting_count > (length - HEADER_SIZE) / record_size || posting_count > SIZE_MAX / sizeof(posting)) {
        return NULL;
    }
    size_t documents_end = length - posting_count * record_size;
    if (count > (documents_end - HEADER_SIZE) / U32_SIZE) { return NULL; }
    ttrigrams *index = new_index(unit, count);
    if (!index) { return NULL; }
    size_t offset = HEADER_SIZE;
    for (size_t i = 0; i < count; ++i) {
        if (documents_end - offset < U32_SIZE) { goto invalid; }
        size_t units = (size_t)read_be(bytes + offset, U32_SIZE);
        offset += U32_SIZE;
        size_t width = byte ? 1 : U32_SIZE;
        if (units > TTRIGRAMS_MAX_TEXT_LENGTH || units > (documents_end - offset) / width) { goto invalid; }
        document *doc = &index->documents[i];
        doc->length = units;
        doc->data = calloc(units + 1, unit_size(unit));
        if (!doc->data) { goto invalid; }
        if (byte) {
            if (memchr(bytes + offset, 0, units)) { goto invalid; }
            memcpy(doc->data, bytes + offset, units);
            offset += units;
        } else {
            int *scalars = doc->data;
            size_t utf8_length = 0;
            for (size_t j = 0; j < units; ++j, offset += U32_SIZE) {
                uint32_t ch = (uint32_t)read_be(bytes + offset, U32_SIZE);
                size_t n = scalar_width(ch);
                utf8_length += n;
                if (!n || utf8_length > TTRIGRAMS_MAX_TEXT_LENGTH) { goto invalid; }
                scalars[j] = (int)ch;
            }
        }
    }
    if (offset != documents_end) { goto invalid; }
    index->postings = posting_count ? malloc(posting_count * sizeof(posting)) : NULL;
    if (posting_count && !index->postings) { goto invalid; }
    index->posting_count = posting_count;
    for (size_t i = 0; i < posting_count; ++i, offset += record_size) {
        posting value = {read_be(bytes + offset, gram_size), (size_t)read_be(bytes + offset + gram_size, U32_SIZE)};
        if (value.document >= count || !valid_gram(unit, value.gram) ||
            (i && compare_postings(&index->postings[i - 1], &value) >= 0)) { goto invalid; }
        index->postings[i] = value;
    }
    return index;
invalid:
    ttrigrams_destroy(index);
    return NULL;
}

ttrigrams *ttrigrams_load(const void *data, size_t length) {
    return ttrigrams_load_index(data, length, 0);
}

static unsigned short minimum(unsigned short a, unsigned short b) { return a < b ? a : b; }

static int substring_distance(ttrigrams_unit unit, const document *doc, ttrigrams_text query) {
    unsigned short previous[TTRIGRAMS_MAX_QUERY_LENGTH + 1];
    unsigned short current[TTRIGRAMS_MAX_QUERY_LENGTH + 1];
    for (size_t i = 0; i <= query.length; ++i) { previous[i] = (unsigned short)i; }
    int best = (int)query.length;
    for (size_t i = 0; i < doc->length; ++i) {
        uint32_t ch = unit_at(unit, doc->data, i);
        current[0] = 0;
        for (size_t j = 1; j <= query.length; ++j) {
            current[j] = minimum(minimum(current[j - 1] + 1, previous[j] + 1),
                                 previous[j - 1] + (ch != unit_at(unit, query.data, j - 1)));
        }
        if (current[query.length] < best) { best = current[query.length]; }
        memcpy(previous, current, (query.length + 1) * sizeof(*previous));
    }
    return best;
}

static int contains(ttrigrams_unit unit, const document *doc, ttrigrams_text query) {
    if (unit == TTRIGRAMS_BYTE) { return strstr(doc->data, query.data) != NULL; }
    const int *scalars = doc->data;
    for (size_t i = 0; i + query.length <= doc->length; ++i) {
        if (!memcmp(scalars + i, query.data, query.length * sizeof(int))) { return 1; }
    }
    return 0;
}

int ttrigrams_find(const ttrigrams *index, ttrigrams_text query, int max_distance,
                   ttrigrams_visitor visitor, void *context) {
    if (!index || !visitor || !query.data || !query.length || query.length > TTRIGRAMS_MAX_QUERY_LENGTH ||
        max_distance < 0 || max_distance > 2) { return -1; }
    uint64_t grams[TTRIGRAMS_MAX_QUERY_LENGTH];
    size_t total = unique_grams(index->unit, query.data, query.length, grams);
    size_t *shared = index->count ? calloc(index->count, sizeof(size_t)) : NULL;
    if (index->count && !shared) { return -1; }
    for (size_t i = 0; i < total; ++i) {
        for (size_t j = first_posting(index, grams[i]); j < index->posting_count && index->postings[j].gram == grams[i]; ++j) {
            ++shared[index->postings[j].document];
        }
    }
    int status = 0;
    for (size_t i = 0; i < index->count; ++i) {
        if (total && !shared[i]) { continue; }
        const document *doc = &index->documents[i];
        int distance = 0;
        if (!contains(index->unit, doc, query)) {
            if (!total || !max_distance) { continue; }
            distance = substring_distance(index->unit, doc, query);
            if (distance > max_distance) { continue; }
        }
        ttrigrams_match match = {i, distance, shared[i], total};
        status = visitor(&match, context);
        if (status) { break; }
    }
    free(shared);
    return status;
}

int ttrigrams_search(const ttrigrams *index, const char *query, int max_distance,
                     ttrigrams_visitor visitor, void *context) {
    if (!index || index->unit != TTRIGRAMS_BYTE) { return -1; }
    size_t length = bounded_length(query, TTRIGRAMS_MAX_QUERY_LENGTH);
    ttrigrams_text text = {query, length};
    return ttrigrams_find(index, text, max_distance, visitor, context);
}
