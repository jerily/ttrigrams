#include <tcl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "ttrigramsInt.h"

#if TCL_MAJOR_VERSION < 9
typedef int Tcl_Size;
#define Tcl_CreateObjCommand2 Tcl_CreateObjCommand
#endif

static int error(Tcl_Interp *interp, const char *message) {
    Tcl_SetObjResult(interp, Tcl_NewStringObj(message, -1));
    return TCL_ERROR;
}

static const char *get_text(Tcl_Interp *interp, Tcl_Obj *object, Tcl_Size limit, int allow_empty) {
    Tcl_Size length;
    const char *text = Tcl_GetStringFromObj(object, &length);
    if ((!allow_empty && !length) || length > limit || memchr(text, '\0', (size_t)length)) {
        error(interp, "invalid string length or embedded NUL");
        return NULL;
    }
    for (Tcl_Size i = 0; i + 1 < length; ++i) {
        if ((unsigned char)text[i] == 0xc0 && (unsigned char)text[i + 1] == 0x80) {
            error(interp, "embedded NUL is not supported");
            return NULL;
        }
    }
    return text;
}

static void delete_index(void *data) { ttrigrams_destroy(data); }

static int append_match(const ttrigrams_match *match, void *context) {
    Tcl_Obj *fields[] = {
        Tcl_NewStringObj("document", -1), Tcl_NewWideIntObj((Tcl_WideInt)match->document),
        Tcl_NewStringObj("distance", -1), Tcl_NewIntObj(match->distance),
        Tcl_NewStringObj("shared_trigrams", -1), Tcl_NewWideIntObj((Tcl_WideInt)match->shared_trigrams),
        Tcl_NewStringObj("query_trigrams", -1), Tcl_NewWideIntObj((Tcl_WideInt)match->query_trigrams)
    };
    return Tcl_ListObjAppendElement(NULL, context, Tcl_NewListObj(8, fields));
}

#if TCL_MAJOR_VERSION >= 9
static int get_unit(Tcl_Interp *interp, Tcl_Obj *const pair[], ttrigrams_unit *unit) {
    static const char *const options[] = {"-unit", "--unit", NULL};
    static const char *const units[] = {"byte", "codepoint", NULL};
    int option, selected;
    if (Tcl_GetIndexFromObj(interp, pair[0], options, "option", TCL_EXACT, &option) != TCL_OK ||
        Tcl_GetIndexFromObj(interp, pair[1], units, "unit", TCL_EXACT, &selected) != TCL_OK) {
        return TCL_ERROR;
    }
    *unit = (ttrigrams_unit)selected;
    return TCL_OK;
}
#endif

static int get_view(Tcl_Interp *interp, Tcl_Obj *obj, Tcl_Size limit, int allow_empty,
                    ttrigrams_unit unit, ttrigrams_text *view) {
#if TCL_MAJOR_VERSION >= 9
    if (unit == TTRIGRAMS_CODEPOINT) {
        Tcl_Size length;
        const int *scalars = Tcl_GetUnicodeFromObj(obj, &length);
        if ((!allow_empty && !length) || length > limit ||
            !ttrigrams_valid_codepoints(scalars, (size_t)length, (size_t)limit)) {
            return error(interp, "invalid Unicode scalar or string length");
        }
        *view = (ttrigrams_text){scalars, (size_t)length};
        return TCL_OK;
    }
#else
    (void)unit;
#endif
    const char *bytes = get_text(interp, obj, limit, allow_empty);
    if (!bytes) { return TCL_ERROR; }
    *view = (ttrigrams_text){bytes, strlen(bytes)};
    return TCL_OK;
}

static int index_command(void *data, Tcl_Interp *interp, Tcl_Size objc, Tcl_Obj *const objv[]) {
    static const char *operations[] = {"search", "destroy", "serialize", "count", NULL};
    enum {SEARCH, DESTROY, SERIALIZE, COUNT};
    int operation;
    if (objc < 2) {
        Tcl_WrongNumArgs(interp, 1, objv, "search|destroy|serialize|count ?args?");
        return TCL_ERROR;
    }
    if (Tcl_GetIndexFromObj(interp, objv[1], operations, "operation", TCL_EXACT, &operation) != TCL_OK) {
        return TCL_ERROR;
    }
    if (operation == COUNT) {
        if (objc != 2) { Tcl_WrongNumArgs(interp, 2, objv, NULL); return TCL_ERROR; }
        Tcl_SetObjResult(interp, Tcl_NewWideIntObj((Tcl_WideInt)ttrigrams_count(data)));
        return TCL_OK;
    }
    if (operation == SERIALIZE) {
        if (objc != 2) { Tcl_WrongNumArgs(interp, 2, objv, NULL); return TCL_ERROR; }
        size_t length;
        unsigned char *bytes = ttrigrams_serialize(data, &length);
        if (!bytes) { return error(interp, "cannot serialize index"); }
        if (length > INT_MAX) { free(bytes); return error(interp, "snapshot exceeds Tcl size limit"); }
        Tcl_SetObjResult(interp, Tcl_NewByteArrayObj(bytes, (Tcl_Size)length));
        free(bytes);
        return TCL_OK;
    }
    if (operation == DESTROY) {
        if (objc != 2) { Tcl_WrongNumArgs(interp, 2, objv, NULL); return TCL_ERROR; }
        return Tcl_DeleteCommand(interp, Tcl_GetString(objv[0]));
    }
    const char *search_args = "query ?max_distance?";
    ttrigrams_unit unit = ttrigrams_index_unit(data);
#if TCL_MAJOR_VERSION >= 9
    search_args = "query ?max_distance? ?-unit byte|codepoint?";
    if (objc == 5 || objc == 6) {
        ttrigrams_unit requested;
        if (get_unit(interp, objv + objc - 2, &requested) != TCL_OK) { return TCL_ERROR; }
        if (requested != unit) { return error(interp, "search unit must match the index unit"); }
        objc -= 2;
    }
#endif
    if (objc != 3 && objc != 4) {
        Tcl_WrongNumArgs(interp, 2, objv, search_args);
        return TCL_ERROR;
    }
    ttrigrams_text query;
    if (get_view(interp, objv[2], TTRIGRAMS_MAX_QUERY_LENGTH, 0, unit, &query) != TCL_OK) { return TCL_ERROR; }
    int distance = 2;
    if (objc == 4 && Tcl_GetIntFromObj(interp, objv[3], &distance) != TCL_OK) { return TCL_ERROR; }
    if (distance < 0 || distance > 2) { return error(interp, "max_distance must be 0, 1 or 2"); }
    Tcl_Obj *matches = Tcl_NewListObj(0, NULL);
    Tcl_IncrRefCount(matches);
    int status = ttrigrams_find(data, query, distance, append_match, matches);
    if (!status) { Tcl_SetObjResult(interp, matches); }
    Tcl_DecrRefCount(matches);
    return status ? error(interp, "trigram search failed") : TCL_OK;
}

static int create_command(void *data, Tcl_Interp *interp, Tcl_Size objc, Tcl_Obj *const objv[]) {
    (void)data;
    ttrigrams_unit unit = TTRIGRAMS_BYTE;
    const char *args = "command_name texts";
    int name_arg = 1;
#if TCL_MAJOR_VERSION >= 9
    args = "?-unit byte|codepoint? command_name texts";
    if (objc == 5) {
        const char *first = Tcl_GetString(objv[1]);
        int leading = !strcmp(first, "-unit") || !strcmp(first, "--unit");
        if (get_unit(interp, objv + (leading ? 1 : 3), &unit) != TCL_OK) { return TCL_ERROR; }
        name_arg = leading ? 3 : 1;
        objc -= 2;
    }
#endif
    if (objc != 3) { Tcl_WrongNumArgs(interp, 1, objv, args); return TCL_ERROR; }
    const char *name = get_text(interp, objv[name_arg], 255, 0);
    if (!name) { return TCL_ERROR; }
    Tcl_CmdInfo info;
    if (Tcl_GetCommandInfo(interp, name, &info)) { return error(interp, "command already exists"); }
    Tcl_Size count;
    Tcl_Obj **objects;
    if (Tcl_ListObjGetElements(interp, objv[name_arg + 1], &count, &objects) != TCL_OK) { return TCL_ERROR; }
    if ((size_t)count > SIZE_MAX / sizeof(ttrigrams_text)) { return error(interp, "too many documents"); }
    ttrigrams_text *texts = count ? malloc((size_t)count * sizeof(*texts)) : NULL;
    if (count && !texts) { return error(interp, "cannot allocate document list"); }
    for (Tcl_Size i = 0; i < count; ++i) {
        if (get_view(interp, objects[i], TTRIGRAMS_MAX_TEXT_LENGTH, 1, unit, &texts[i]) != TCL_OK) {
            free(texts);
            return TCL_ERROR;
        }
    }
    ttrigrams *index = ttrigrams_build(unit, texts, (size_t)count);
    free(texts);
    if (!index) { return error(interp, "cannot allocate trigram index"); }
    Tcl_Command command = Tcl_CreateObjCommand2(interp, name, index_command, index, delete_index);
    if (!command) { ttrigrams_destroy(index); return TCL_ERROR; }
    Tcl_Obj *full_name = Tcl_NewObj();
    Tcl_GetCommandFullName(interp, command, full_name);
    Tcl_SetObjResult(interp, full_name);
    return TCL_OK;
}

static int load_command(void *data, Tcl_Interp *interp, Tcl_Size objc, Tcl_Obj *const objv[]) {
    (void)data;
    if (objc != 3) { Tcl_WrongNumArgs(interp, 1, objv, "command_name bytes"); return TCL_ERROR; }
    const char *name = get_text(interp, objv[1], 255, 0);
    if (!name) { return TCL_ERROR; }
    Tcl_CmdInfo info;
    if (Tcl_GetCommandInfo(interp, name, &info)) { return error(interp, "command already exists"); }
    Tcl_Size length;
    const unsigned char *bytes = Tcl_GetByteArrayFromObj(objv[2], &length);
    ttrigrams *index = ttrigrams_load_index(bytes, (size_t)length, TCL_MAJOR_VERSION >= 9);
    if (!index) { return error(interp, "invalid index snapshot or allocation failure"); }
    Tcl_Command command = Tcl_CreateObjCommand2(interp, name, index_command, index, delete_index);
    if (!command) { ttrigrams_destroy(index); return TCL_ERROR; }
    Tcl_Obj *full_name = Tcl_NewObj();
    Tcl_GetCommandFullName(interp, command, full_name);
    Tcl_SetObjResult(interp, full_name);
    return TCL_OK;
}

DLLEXPORT int Ttrigrams_Init(Tcl_Interp *interp) {
#if TCL_MAJOR_VERSION >= 9
    if (!Tcl_InitStubs(interp, "9.0", 0)) { return TCL_ERROR; }
#else
    if (!Tcl_InitStubs(interp, "8.6", 0)) { return TCL_ERROR; }
#endif
    if (!Tcl_FindNamespace(interp, "::ttrigrams", NULL, 0) &&
        !Tcl_CreateNamespace(interp, "::ttrigrams", NULL, NULL)) { return TCL_ERROR; }
    Tcl_CreateObjCommand2(interp, "::ttrigrams::create", create_command, NULL, NULL);
    Tcl_CreateObjCommand2(interp, "::ttrigrams::load", load_command, NULL, NULL);
    return Tcl_PkgProvide(interp, "ttrigrams", TTRIGRAMS_VERSION);
}
