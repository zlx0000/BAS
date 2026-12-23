// Copyright (C) 2026 leo z <zlx20010815@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

/* This file is part of BAS.
 *
 * BAS is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version.
 *
 * BAS is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along with
 * BAS. If not, see <https://www.gnu.org/licenses/>.
 */

#include "bas.h"
#include <math.h>
#include <unistd.h>

#define TRUE_VAL ((Value){.type = BOOL_VAL, .value.intVal = true})
#define FALSE_VAL ((Value){.type = BOOL_VAL, .value.intVal = false})
#define ERR(str, err) {fprintf(stderr, "%s\n", str); return ERRVAL(err);}
#define ERRVAL(err) ((Value) {.type = ERR_VAL, .value.errVal = err})
#define IS_ERR(x) (x.type == ERR_VAL)
#define ERR_RETURN_EVAL(err) {if (__unlikely(IS_ERR(err))) return ERRVAL(err.value.errVal);}
#define DEF_VAL ((Value){.type = INT_VAL, .value.intVal = 0})
#define NO_BUILT_IN_NAMES \
        if (strcasecmp(name, "NEW") == 0 \
        || strcasecmp(name, "LEN") == 0 \
        || strcasecmp(name, "COS") == 0 \
        || strcasecmp(name, "SIN") == 0 \
        || strcasecmp(name, "COSF") == 0 \
        || strcasecmp(name, "SINF") == 0 \
        || strcasecmp(name, "TAN") == 0 \
        || strcasecmp(name, "TANF") == 0 \
        || strcasecmp(name, "EXP") == 0 \
        || strcasecmp(name, "INT") == 0 \
        || strcasecmp(name, "FLOAT") == 0 \
        || strcasecmp(name, "TRUE") == 0 \
        || strcasecmp(name, "FALSE") == 0 \
        || strcasecmp(name, "ARGC") == 0 \
        || strcasecmp(name, "ARGV") == 0 \
        || strcasecmp(name, "FOPEN") == 0 \
        || strcasecmp(name, "GETCHAR") == 0 \
        || strcasecmp(name, "GETINT") == 0 \
        || strcasecmp(name, "GETKEY") == 0 \
        || strcasecmp(name, "BAND") == 0 \
        || strcasecmp(name, "BOR") == 0 \
        || strcasecmp(name, "BXOR") == 0 \
        || strcasecmp(name, "BNOT") == 0 \
        || strcasecmp(name, "SHL") == 0 \
        || strcasecmp(name, "SHR") == 0 \
        || strcasecmp(name, "USHR") == 0 \
        || strcasecmp(name, "ROL") == 0 \
        || strcasecmp(name, "ROR") == 0 \
        || strcasecmp(name, "MREAD") == 0 \
        || strcasecmp(name, "OS") == 0 \
        || strcasecmp(name, "SYSCALL") == 0 \
        || strcasecmp(name, "MWRITE") == 0) { \
        ERR("cannot use built-in names", ERR_VAL_NULL); \
    }

extern int argc_g;
extern char **argv_g;

static VarListNode global;
static VarListNode local;
static ArrPtrList tmp_arr;
static ArrPtrList arrPtrList;
static ArrPtrList accessdArr;
static Stack for_st;
static Stack while_st;
Stack shadow_st;
Stack if_st;
enum If_State if_state = IF_BEFORE;
bool while_skip = false;
bool for_skip = false;
extern bool in_fun_def;
extern BasFunction *def_fun;
char *def_fun_name;
extern Stack def_shadow_st;
bool in_fun;
BasFunction *cur_fun;
bool is_ret = false;
extern bool is_repl;
extern bool is_exit;
//bool in_args = false;
//Stack arg_st;
int arg_depth = 0;

struct CallStack {
    int pc;
    BasFunction *cur_fun;
    VarListNode local;
    ArrPtrList tmp_arr;
    Stack for_st;
    Stack while_st;
    bool while_skip;
    bool for_skip;
    Stack if_st;
    Stack shadow_st;
    enum If_State if_state;
    int arg_depth;
    //bool in_args;
    //Stack arg_st;
};

struct CallStack call_st[CALL_STACK_SIZE];
int a = sizeof (call_st);
int call_st_size = 0;

bool key_mode = false;
#ifndef WIN32
struct termios old_term;

void enable_key_mode(void)
{
    struct termios term;
    tcgetattr(STDIN_FILENO, &old_term);
    term = old_term;
    term.c_lflag &= ~(ICANON | ECHO);
    tcsetattr(STDIN_FILENO, TCSANOW, &term);
}

void restore_terminal(void)
{
    tcsetattr(STDIN_FILENO, TCSANOW, &old_term);
}
#else
static DWORD old_mode;

void enable_key_mode(void)
{
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    GetConsoleMode(h, &old_mode);
    DWORD mode = old_mode;
    mode &= ~ENABLE_LINE_INPUT;
    mode &= ~ENABLE_ECHO_INPUT;
    SetConsoleMode(h, mode);
}

void restore_terminal(void)
{
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    SetConsoleMode(h, old_mode);
}
#endif

static inline int64_t bitsToInt(uint64_t x)
{
    if (x <= INT64_MAX)
        return (int64_t)x;

    return -1 - (int64_t)(UINT64_MAX - x);
}

// Reallocate a buffer, or free it and return NULL when size is zero.
void *resize(void *ptr, size_t size)
{
    if (size == 0) {
        free(ptr);
        return NULL;
    } else {
        return realloc(ptr, size);
    }
}

int lineNum_to_pc(int lineNum)
{
    if (in_fun) {
        for (int i = 0; i < cur_fun->lineCount; i++) {
            if (cur_fun->lines[i]->childCount > 1 && cur_fun->lines[i]->children[0]->token->literal.intValue == lineNum)
                return i;
        }
    } else {
        for (int i = 0; i < prog.lineCount; i++) {
            if (prog.lines[i]->childCount > 1 && prog.lines[i]->children[0]->token->literal.intValue == lineNum)
                return i;
        }
    }
    return -1;
}

bool is_if_else_or_fi(ParseTreeNode *node)
{
    unsigned int i = node->childCount - 1;
    return ((node->children[i]->type == IF
             && node->children[i]->childCount == 1)
        || node->children[i]->type == ELSE
        || node->children[i]->type == ELIF
        || node->children[i]->type == FI);
}

// this is shit
bool is_if_else_or_fi_or_while_or_done_or_for_or_next(ParseTreeNode *node)
{
    unsigned int i = node->childCount - 1;
    return ((node->children[i]->type == IF
             && node->children[i]->childCount == 1)
        || node->children[i]->type == ELSE
        || node->children[i]->type == ELIF
        || node->children[i]->type == FI
        || node->children[i]->type == DO_WHILE
        || node->children[i]->type == DONE
        || node->children[i]->type == FOR
        || node->children[i]->type == NEXT);
}

void init_eval()
{
    global.next = NULL;
    global.var.name = NULL;
    arrPtrList.ptr = NULL;
    arrPtrList.next = NULL;
    arrPtrList.isReachable = true;
    accessdArr.ptr = NULL;
    accessdArr.next = NULL;
    for_st.size = 0;
    if_st.size = 0;
    shadow_st.size = 0;
}

// Test pointer membership without dereferencing the buffer.
bool findArrPtr(Value *ptr, ArrPtrList *list) {
    ArrPtrList *cur = list;
    while (cur->next != NULL) {
        cur = cur->next;
        if (cur->ptr == ptr)
            return true;
    }
    return false;
}

// Deprecated: O(n) lookup; use the array's reg for live allocations.
// Returns the matching bookkeeping node, or NULL.
ArrPtrList *retriveArrPtr(Value *ptr, ArrPtrList *list) {
    ArrPtrList *cur = list;
    while (cur->next != NULL) {
        cur = cur->next;
        if (cur->ptr == ptr)
            return cur;
    }
    return NULL;
}

// Count currently registered array buffers.
int allocate_cnt() {
    ArrPtrList *cur = &arrPtrList;
    int cnt = 0;
    while (cur->next != NULL) {
        cur = cur->next;
        cnt++;
    }
    return cnt;
}

#ifdef WIN32
static int xp_fseek(FILE *fp, int64_t offset, int origin)
{
    if (offset < LONG_MIN || offset > LONG_MAX) {
        errno = ERANGE;
        return -1;
    }
    return fseek(fp, (long)offset, origin);
}
#endif

// Prepend a bookkeeping node and return it as POINTER_VAL; duplicates are unchecked.
Value insertArrPtr(Value *ptr, int size, ArrPtrList *reg, Value *param, bool isStale, ArrPtrList *list)
{
    ArrPtrList *cur = list;
    ArrPtrList *v = calloc(1, sizeof(ArrPtrList));
    v->ptr = ptr;
    v->size = size;
    v->reg = reg;
    v->param = param;
    /*
    while (cur->next != NULL) {
        cur = cur->next;
        if (cur->ptr == ptr) {
            if (v) free(v);
            return ERRVAL(VAR_ALREADY_EXIST);
        }
    }
    */
    v->next = list->next;
    list->next = v;
    Value ret;
    ret.type = POINTER_VAL;
    ret.value.pointer = v;
    return ret;
}

// Remove the first matching node without freeing its array buffer.
Value delArrPtr(Value *ptr, ArrPtrList *list)
{
    ArrPtrList *cur = list;
    ArrPtrList *prev;
    Value v;
    while (cur->next != NULL) {
        prev = cur;
        cur = cur->next;
        if (cur->ptr == ptr) {
            prev->next = cur->next;
            free(cur);
            return DEF_VAL;
        }
    }
    ERR("no such pointer", VAR_NOT_FOUND);
}

// Free bookkeeping nodes after the sentinel; leave array buffers intact.
void free_arr_list(ArrPtrList *ptr)
{
    ArrPtrList *cur = ptr;
    ArrPtrList *next = cur->next;
    while (next != NULL) {
        cur = next;
        next = cur->next;
        free(cur);
    }
    ptr->next = NULL;
}

// Free variable nodes after the sentinel; leave referenced names and buffers intact.
void free_local_list(VarListNode *ptr)
{
    VarListNode *cur = ptr;
    VarListNode *next = cur->next;
    while (next != NULL) {
        cur = next;
        next = cur->next;
        free(cur);
    }
    ptr->next = NULL;
}

// Flag one array descriptor from completed reachability marks, before sweeping.
void mark_stale_deep(Value *arr, Value *until)
{
    if (arr->type != ARR_VAL)
        return;

    ArrPtrList *reg = arr->value.arr.reg;
    arr->value.arr.isStale = !reg
        || arr->value.arr.ptr == until
        || !reg->isReachable;
}

// Initialize array variables as stale before recomputing their flags.
static void reset_stale_variables(VarListNode *cur)
{
    while (cur != NULL) {
        if (cur->var.val.type == ARR_VAL)
            cur->var.val.value.arr.isStale = true;
        cur = cur->next;
    }
}

// Initialize every temporary root as stale, including roots omitted from marking.
static void reset_stale_temporaries(ArrPtrList *cur)
{
    while (cur != NULL) {
        cur->isStale = true;
        cur = cur->next;
    }
}

void reset_scan_flag()
{
    ArrPtrList *cur = &arrPtrList;
    while (cur->next != NULL) {
        cur = cur->next;
        cur->isScanned = false;
    }
}

// Reset stale flags, then classify references after all marking and before gc().
void mark_stale(Value *until, bool include_tmp)
{
    // Start a fresh stale pass, including roots omitted from the marking pass.
    ArrPtrList *allocation = arrPtrList.next;
    while (allocation != NULL) {
        size_t i = 0;
        while (i < allocation->size) {
            if (allocation->ptr[i].type == ARR_VAL)
                allocation->ptr[i].value.arr.isStale = true;
            i++;
        }
        allocation = allocation->next;
    }
    reset_stale_variables(global.next);
    reset_stale_variables(local.next);
    reset_stale_temporaries(tmp_arr.next);
    int frame = 0;
    while (frame < call_st_size) {
        reset_stale_variables(call_st[frame].local.next);
        reset_stale_temporaries(call_st[frame].tmp_arr.next);
        frame++;
    }

    // Scan each buffer once. This covers nested values without recursion,
    // including cycles and multiple references to the same allocation.
    allocation = arrPtrList.next;
    while (allocation != NULL) {
        size_t i = 0;
        while (i < allocation->size) {
            mark_stale_deep(&allocation->ptr[i], until);
            i++;
        }
        allocation = allocation->next;
    }

    VarListNode *cur = global.next;
    while (cur != NULL) {
        mark_stale_deep(&cur->var.val, until);
        cur = cur->next;
    }

    if (include_tmp) {
        ArrPtrList *p = tmp_arr.next;
        while (p != NULL) {
            p->isStale = !p->reg || p->ptr == until
                || !p->reg->isReachable;
            p = p->next;
        }
    }

    cur = local.next;
    while (cur != NULL) {
        mark_stale_deep(&cur->var.val, until);
        cur = cur->next;
    }

    int i = 0;
    while (i < call_st_size) {
        cur = call_st[i].local.next;
        while (cur != NULL) {
            mark_stale_deep(&cur->var.val, until);
            cur = cur->next;
        }

        ArrPtrList *p = call_st[i].tmp_arr.next;
        while (p != NULL) {
            p->isStale = !p->reg || p->ptr == until
                || !p->reg->isReachable;
            p = p->next;
        }
        i++;
    }
}

// Extend a marking pass through nested arrays, excluding until and stopping at cycles.
void mark_reachable_deep(ArrPtrList *arr, int size, Value *until)
{
    if (arr != NULL && (!until || arr->ptr != until) && !arr->isReachable) {
        arr->isReachable = true;
        for (int i = 0; i < size; i++) {
            if (((arr->ptr) + i)->type == ARR_VAL) {
                mark_reachable_deep(((arr->ptr) + i)->value.arr.reg,
                        ((arr->ptr) + i)->value.arr.size, until);
            }
        }
    }
}

// Reset marks and trace roots; include_tmp adds current temporaries, until is excluded.
void mark_reachable(Value *until, bool include_tmp)
{
    {
        ArrPtrList *cur = &arrPtrList;
        while (cur->next != NULL) {
            cur = cur->next;
            cur->isReachable = false;
        }
    }

    VarListNode *cur = &global;
    while (cur->next != NULL) {
        cur = cur->next;
        if (cur->var.val.type == ARR_VAL) {
            //ArrPtrList *arr = retriveArrPtr(cur->var.val.value.arr.ptr
            //                                    ,&arrPtrList);
            if ((!until || cur->var.val.value.arr.ptr != until) /*&& arr != NULL*/) {
                //arr->isReachable = true;
                mark_reachable_deep(cur->var.val.value.arr.reg,
                    cur->var.val.value.arr.size, until);
            }
        }
    }
    if (include_tmp){
        ArrPtrList *cur = &tmp_arr;
        while (cur->next != NULL) {
            cur = cur->next;
            //ArrPtrList *arr = retriveArrPtr(cur->var.val.value.arr.ptr
            //                                    ,&arrPtrList);
            if ((!until || cur->ptr != until) /*&& arr != NULL*/) {
                //arr->isReachable = true;
                mark_reachable_deep(cur->reg,
                    cur->size, until);
            }
        }
    }
    cur = &local;
    while (cur->next != NULL) {
        cur = cur->next;
        if (cur->var.val.type == ARR_VAL) {
            //ArrPtrList *arr = retriveArrPtr(cur->var.val.value.arr.ptr
            //                                    ,&arrPtrList);
            if ((!until || cur->var.val.value.arr.ptr != until) /*&& arr != NULL*/) {
                //arr->isReachable = true;
                mark_reachable_deep(cur->var.val.value.arr.reg,
                    cur->var.val.value.arr.size, until);
            }
        }
    }
    for (int i = 0; i < call_st_size; i++) {
        cur = &call_st[i].local;
        while (cur->next != NULL) {
            cur = cur->next;
            if (cur->var.val.type == ARR_VAL) {
                //ArrPtrList *arr = retriveArrPtr(cur->var.val.value.arr.ptr
                //                                    ,&arrPtrList);
                if ((!until || cur->var.val.value.arr.ptr != until) /*&& arr != NULL*/) {
                    //arr->isReachable = true;
                    mark_reachable_deep(cur->var.val.value.arr.reg,
                        cur->var.val.value.arr.size, until);
                }
            }
        }
        ArrPtrList *p = &call_st[i].tmp_arr;
        while (p->next != NULL) {
            p = p->next;
            mark_reachable_deep(
                p->reg,
                p->size, until
            );
        }
    }
}

// Sweep unmarked buffers and registry nodes after marking reachability and stale flags.
void gc()
{
    ArrPtrList *cur = arrPtrList.next;
    ArrPtrList *prev = &arrPtrList;
    while (cur != NULL) {
        ArrPtrList *next = cur->next;
        if (!cur->isReachable) {
            prev->next = next;
            free(cur->ptr);
            free(cur);
        } else {
            prev = cur;
        }
        cur = next;
    }
}

Value retriveVar(char *name) {
    VarListNode *cur = &local;
    Value v;
    while (cur->next != NULL) {
        cur = cur->next;
        if (strcasecmp(cur->var.name, name) == 0) {
            v.type = cur->var.val.type;
            v.value = cur->var.val.value;
            if (v.type == FUN_VAL) {
                v.is_ref = true;
            }
            return v;
        }
    }
    cur = &global;
    while (cur->next != NULL) {
        cur = cur->next;
        if (strcasecmp(cur->var.name, name) == 0) {
            v.type = cur->var.val.type;
            v.value = cur->var.val.value;
            if (v.type == FUN_VAL) {
                v.is_ref = true;
            }
            return v;
        }
    }
    return (Value) {
        .type = ERR_VAL,
        .value.errVal = VAR_NOT_FOUND
    };
}

bool findVar(char *name) {
    VarListNode *cur = &local;
    while (cur->next != NULL) {
        cur = cur->next;
        if (strcasecmp(cur->var.name, name) == 0)
            return true;
    }
    cur = &global;
    while (cur->next != NULL) {
        cur = cur->next;
        if (strcasecmp(cur->var.name, name) == 0)
            return true;
    }
    return false;
}

// Zero stale nested references in a live buffer;
void del_freed_arr_pointer_in_var_deep(struct Array *arr)
{
    Value *ptr = arr->ptr;
    int size = arr->size;
    if (!arr->reg->isScanned) {
        arr->reg->isScanned = true;
        for (int i = 0; i < size; i++) {
            if ((ptr + i)->type == ARR_VAL) {
                if ((ptr + i)->value.arr.isStale) {
                    (ptr + i)->type = INT_VAL;
                    (ptr + i)->value.intVal = 0;
                } else {
                    del_freed_arr_pointer_in_var_deep(
                        &(ptr + i)->value.arr
                    );
                }
            }
        }
    }
}

// After sweeping, clear stale variables and nested references and remove stale roots.
void del_freed_arr_pointer_in_var()
{
    VarListNode *cur;
    cur = &local;
    reset_scan_flag();
    while (cur->next != NULL) {
        cur = cur->next;
        if (cur->var.val.type == ARR_VAL) {
            if (cur->var.val.value.arr.isStale) {
                cur->var.val = DEF_VAL;
                continue;
            }
            del_freed_arr_pointer_in_var_deep(
                &cur->var.val.value.arr
            );
        }
    }
    for (int i = 0; i < call_st_size; i++) {
        cur = &call_st[i].local;
        while (cur->next != NULL) {
            cur = cur->next;
            if (cur->var.val.type == ARR_VAL) {
                if (cur->var.val.value.arr.isStale) {
                    cur->var.val = DEF_VAL;
                    continue;
                }
                del_freed_arr_pointer_in_var_deep(
                    &cur->var.val.value.arr
                );
            }
        }

        ArrPtrList *c = call_st[i].tmp_arr.next;
        ArrPtrList *p = &call_st[i].tmp_arr;
        while (c != NULL) {
            ArrPtrList *next = c->next;
            if (c->isStale) {
                p->next = next;
                c->ptr = NULL;
                c->size = 0;
                if (c->param)
                    *c->param = DEF_VAL;
                free(c);
            } else {
                p = c;
                struct Array arr = {
                    .ptr = c->ptr,
                    .size = c->size,
                    .reg = c->reg
                };
                del_freed_arr_pointer_in_var_deep(&arr);
            }
            c = next;
        }
    }
    cur = &global;
    while (cur->next != NULL) {
        cur = cur->next;
        if (cur->var.val.type == ARR_VAL) {
            if (cur->var.val.value.arr.isStale) {
                cur->var.val = DEF_VAL;
                continue;
            }
            del_freed_arr_pointer_in_var_deep(
                &cur->var.val.value.arr
            );
        }
    }
    ArrPtrList *c = tmp_arr.next;
    ArrPtrList *p = &tmp_arr;
    while (c != NULL) {
        ArrPtrList *next = c->next;
        if (c->isStale) {
            p->next = next;
            c->ptr = NULL;
            c->size = 0;
            if (c->param)
                *c->param = DEF_VAL;
            free(c);
        } else {
            p = c;
            struct Array arr = {
                .ptr = c->ptr,
                .size = c->size,
                .reg = c->reg
            };
            del_freed_arr_pointer_in_var_deep(&arr);
        }
        c = next;
    }
}

Value modVar(char *name, Value val) {
    VarListNode *cur = &local;
    while (cur->next != NULL) {
        cur = cur->next;
        if (strcasecmp(cur->var.name, name) == 0) {
            if (cur->var.val.type == FUN_VAL &&
                cur->var.val.is_ref == false) {
                ERR("can't overwrite a function", INCOMPATIBLE_TYPES);
            }
            if (cur->var.val.type == MEM_VAL) {
                ERR("can't overwrite MEM_VAL", INCOMPATIBLE_TYPES);
            }
            cur->var.val.type = val.type;
            cur->var.val.value = val.value;
            if (val.type == FUN_VAL) {
                cur->var.val.is_ref = true;
            }
            return val;
        }
    }
    cur = &global;
    while (cur->next != NULL) {
        cur = cur->next;
        if (strcasecmp(cur->var.name, name) == 0) {
            if (cur->var.val.type == FUN_VAL &&
                cur->var.val.is_ref == false) {
                ERR("can't overwrite a function", INCOMPATIBLE_TYPES);
            }
            if (cur->var.val.type == MEM_VAL) {
                ERR("can't overwrite MEM_VAL", INCOMPATIBLE_TYPES);
            }
            cur->var.val.type = val.type;
            cur->var.val.value = val.value;
            if (val.type == FUN_VAL) {
                cur->var.val.is_ref = true;
            }
            return val;
        }
    }
    ERR("variable not found", VAR_NOT_FOUND);
}

// Add or update a variable; names and referenced buffers are shared.
Value insertVar(char *name, Value val, VarListNode *list)
{
    VarListNode *cur = list;
    while (cur->next != NULL) {
        cur = cur->next;
        if (strcasecmp(cur->var.name, name) == 0) {
            return modVar(name, val);
        }
    }
    NO_BUILT_IN_NAMES;
    VarListNode *v = calloc(1, sizeof(VarListNode));
    v->var.name = name;
    v->var.val = val;
    v->next = list->next;
    list->next = v;
    return val;
}

// Add a variable with shared name/value storage; reject duplicate names in this list.
Value insertVar_strict(char *name, Value val, VarListNode *list)
{
    VarListNode *cur = list;
    VarListNode *v = malloc(sizeof(VarListNode));
    v->var.name = name;
    v->var.val = val;
    while (cur->next != NULL) {
        cur = cur->next;
        if (strcasecmp(cur->var.name, name) == 0) {
            free(v);
            return ERRVAL(VAR_ALREADY_EXIST);
        }
    }
    v->next = list->next;
    list->next = v;
    return val;
}

// Remove a variable node; referenced buffers remain registered for later collection.
Value delVar(char *name)
{
    VarListNode *cur = &local;
    VarListNode *prev;
    Value v;
    while (cur->next != NULL) {
        prev = cur;
        cur = cur->next;
        if (strcasecmp(cur->var.name, name) == 0) {
            v.type = cur->var.val.type;
            v.value = cur->var.val.value;
            prev->next = cur->next;
            free(cur);
            return DEF_VAL;
        }
    }
    cur = &global;
    while (cur->next != NULL) {
        prev = cur;
        cur = cur->next;
        if (strcasecmp(cur->var.name, name) == 0) {
            if (cur->var.val.type == FUN_VAL)
                ERR("can not remove this variable", ERR_VAL_NULL);
            v.type = cur->var.val.type;
            v.value = cur->var.val.value;
            prev->next = cur->next;
            free(cur);
            return DEF_VAL;
        }
    }
    ERR("no variables of this name", VAR_NOT_FOUND);
}

Value push(Stack *st, Value val)
{
    if (__unlikely(st->size == CALL_STACK_SIZE)) {
        ERR("stack overflow", STACK_OVERFLOW);
    }
    st->st[st->size++] = val;
    return val;
}

Value pop(Stack *st)
{
    if (__unlikely(st->size == 0)) {
        ERR("stack underflow", STACK_UNDERFLOW);
    }
    return st->st[(st->size--) - 1];
}

Value peek(Stack *st)
{
    if (__unlikely(st->size == 0)) {
        return ERRVAL(STACK_UNDERFLOW);
    }
    return st->st[st->size - 1];
}

void copy_stack(Stack *src, Stack* dst) {
    dst->size = src->size;
    for (int i = 0; i < src->size; i++) {
        dst->st[i] = src->st[i];
    }
}
// Deprecated: recursively free unmarked arrays; prefer a single gc() sweep.
static void free_arr(Value *arr, int size)
{
    ArrPtrList *p = retriveArrPtr(arr, &arrPtrList);
    if (p && !p->isReachable) {
        delArrPtr(arr, &arrPtrList);
        for (int i = 0; i < size; i++) {
            if ((arr + i)->type == ARR_VAL) {
                free_arr((arr + i)->value.arr.ptr,
                         (arr + i)->value.arr.size);
            }
        }
        free(arr);
    }
}

Value call(Value *fun, Value *param, int cnt)
{
    if (fun->type != FUN_VAL) {
        ERR("not an function", INCOMPATIBLE_TYPES);
    }

    if (fun->value.function->param_size != cnt) {
        ERR("param size doesn't match", ERR_VAL_NULL);
    }

    call_st_size++;
    in_fun = true;
    if (call_st_size >= CALL_STACK_SIZE) {
        call_st_size--;
        if (call_st_size == 0) in_fun = false;
        ERR("stack overflow", STACK_OVERFLOW);
    }

    copy_stack(&for_st, &call_st[call_st_size - 1].for_st);
    copy_stack(&while_st, &call_st[call_st_size - 1].while_st);
    copy_stack(&if_st, &call_st[call_st_size - 1].if_st);
    //copy_stack(&arg_st, &call_st[call_st_size - 1].arg_st);
    call_st[call_st_size - 1].cur_fun = cur_fun;
    call_st[call_st_size - 1].if_state = if_state;
    //call_st[call_st_size - 1].in_args = in_args;
    call_st[call_st_size - 1].arg_depth = arg_depth;
    call_st[call_st_size - 1].while_skip = while_skip;
    call_st[call_st_size - 1].for_skip = for_skip;
    call_st[call_st_size - 1].local.next = local.next;
    call_st[call_st_size - 1].tmp_arr.next = tmp_arr.next;
    call_st[call_st_size - 1].pc = pc;

    pc = 0;
    cur_fun = fun->value.function;
    for_st.size = 0;
    while_st.size = 0;
    if_st.size = 0;
    local.next = NULL;
    tmp_arr.next = NULL;
    if_state = IF_BEFORE;
    //in_args = false;
    arg_depth = 0;
    while_skip = false;
    for_skip = false;

    for (int j = 0; j < fun->value.function->param_size; j++) {
        insertVar(fun->value.function->param[j], param[j], &local);
    }
    Value ret = DEF_VAL;
    while (pc >= 0 && pc < fun->value.function->lineCount) {
        if (__unlikely(if_state == IF_EXPECTING_ELSE_OR_FI
			|| if_state == IF_EXPECTING_FI || while_skip || for_skip)) {
			if (is_if_else_or_fi_or_while_or_done_or_for_or_next(fun->value.function->lines[pc]))
				ret = evalLine(fun->value.function->lines[pc]);
			else
				pc++;
		} else
			ret = evalLine(fun->value.function->lines[pc]);
        if (is_ret) {
            pc = call_st[call_st_size - 1].pc;
            if_state = call_st[call_st_size - 1].if_state;
            //in_args = call_st[call_st_size - 1].in_args;
            arg_depth = call_st[call_st_size - 1].arg_depth;
            while_skip = call_st[call_st_size - 1].while_skip;
            for_skip = call_st[call_st_size - 1].for_skip;
            cur_fun = call_st[call_st_size - 1].cur_fun;
            copy_stack(&call_st[call_st_size - 1].for_st, &for_st);
            copy_stack(&call_st[call_st_size - 1].while_st, &while_st);
            copy_stack(&call_st[call_st_size - 1].if_st, &if_st);
            //copy_stack(&call_st[call_st_size - 1].arg_st, &arg_st);
            
            VarListNode *cur = &local;
            bool need_gc = false;
            while (cur->next != NULL) {
                cur = cur->next;
                if (cur->var.val.type == ARR_VAL && cur->var.val.value.arr.is_new) {
                    if (ret.type == ARR_VAL) {
                        if (ret.value.arr.ptr
                            !=
                            cur->var.val.value.arr.ptr) {
                            need_gc = true;
                        } else {
                            ret.value.arr.is_new = true;
                        }
                    } else {
                        need_gc = true;
                    }
                }
                else if (cur->var.val.type == MEM_VAL) {
                    free(cur->var.val.value.memVal.ptr);
                }
            }
            free_local_list(&local);
            if (need_gc) {
                mark_reachable(NULL, false);
                if (ret.type == ARR_VAL)
                    mark_reachable_deep(ret.value.arr.reg, ret.value.arr.size, NULL);
                mark_stale(NULL, false);
                if (ret.type == ARR_VAL)
                    mark_stale_deep(&ret, NULL);
                gc();
                del_freed_arr_pointer_in_var();
            }
            local.next = call_st[call_st_size - 1].local.next;
            free_arr_list(&tmp_arr);
            tmp_arr.next = call_st[call_st_size - 1].tmp_arr.next;
            call_st_size--;

            is_ret = false;
            if (call_st_size == 0) in_fun = false;
            return ret;
        }
        if (IS_ERR(ret)) {
            pc = call_st[call_st_size - 1].pc;
            if_state = call_st[call_st_size - 1].if_state;
            //in_args = call_st[call_st_size - 1].in_args;
            arg_depth = call_st[call_st_size - 1].arg_depth;
            while_skip = call_st[call_st_size - 1].while_skip;
            for_skip = call_st[call_st_size - 1].for_skip;
            cur_fun = call_st[call_st_size - 1].cur_fun;
            copy_stack(&call_st[call_st_size - 1].for_st, &for_st);
            copy_stack(&call_st[call_st_size - 1].while_st, &while_st);
            copy_stack(&call_st[call_st_size - 1].if_st, &if_st);
            //copy_stack(&call_st[call_st_size - 1].arg_st, &arg_st);

            VarListNode *cur = &local;
            bool need_gc = false;
            while (cur->next != NULL) {
                cur = cur->next;
                if (cur->var.val.type == ARR_VAL && cur->var.val.value.arr.is_new) {
                    if (ret.type == ARR_VAL) {
                        if (ret.value.arr.ptr
                            !=
                            cur->var.val.value.arr.ptr) {
                            need_gc = true;
                        } else {
                            ret.value.arr.is_new = true;
                        }
                    } else {
                        need_gc = true;
                    }
                }
                else if (cur->var.val.type == MEM_VAL) {
                    free(cur->var.val.value.memVal.ptr);
                }
            }
            free_local_list(&local);
            if (need_gc) {
                mark_reachable(NULL, false);
                if (ret.type == ARR_VAL)
                    mark_reachable_deep(ret.value.arr.reg, ret.value.arr.size, NULL);
                mark_stale(NULL, false);
                if (ret.type == ARR_VAL)
                    mark_stale_deep(&ret, NULL);
                gc();
                del_freed_arr_pointer_in_var();
            }
            local.next = call_st[call_st_size - 1].local.next;
            free_arr_list(&tmp_arr);
            tmp_arr.next = call_st[call_st_size - 1].tmp_arr.next;
            call_st_size--;

            is_ret = false;
            if (call_st_size == 0) in_fun = false;
            return ret;
        }
    }
    pc = call_st[call_st_size - 1].pc;
    if_state = call_st[call_st_size - 1].if_state;
    //in_args = call_st[call_st_size - 1].in_args;
    arg_depth = call_st[call_st_size - 1].arg_depth;
    while_skip = call_st[call_st_size - 1].while_skip;
    for_skip = call_st[call_st_size - 1].for_skip;
    cur_fun = call_st[call_st_size - 1].cur_fun;
    copy_stack(&call_st[call_st_size - 1].for_st, &for_st);
    copy_stack(&call_st[call_st_size - 1].while_st, &while_st);
    copy_stack(&call_st[call_st_size - 1].if_st, &if_st);
    //copy_stack(&call_st[call_st_size - 1].arg_st, &arg_st);
    VarListNode *cur = &local;
    bool need_gc = false;
    while (cur->next != NULL) {
        cur = cur->next;
        if (cur->var.val.type == ARR_VAL && cur->var.val.value.arr.is_new) {
            if (ret.type == ARR_VAL) {
                if (!(ret.value.arr.ptr
                    ==
                    cur->var.val.value.arr.ptr)) {
                    need_gc = true;
                } else {
                    ret.value.arr.is_new = true;
                }
            } else {
                need_gc = true;
            }
        }
        else if (cur->var.val.type == MEM_VAL) {
            free(cur->var.val.value.memVal.ptr);
        }
    }
    free_local_list(&local);
    if (need_gc) {
        mark_reachable(NULL, false);
        if (ret.type == ARR_VAL)
            mark_reachable_deep(ret.value.arr.reg, ret.value.arr.size, NULL);
        mark_stale(NULL, false);
        if (ret.type == ARR_VAL)
            mark_stale_deep(&ret, NULL);
        gc();
        del_freed_arr_pointer_in_var();
    }
    local.next = call_st[call_st_size - 1].local.next;
    free_arr_list(&tmp_arr);
    tmp_arr.next = call_st[call_st_size - 1].tmp_arr.next;
    call_st_size--;

    is_ret = false;
    if (call_st_size == 0) in_fun = false;
    if (ret.type == MEM_VAL) {
        ERR("cannot return MEM_VAL", ERR_VAL_NULL);
    }
    return ret;
}

void printArr(Value *val, int depth)
{
    if (depth > 1024) {
        printf("...");
        return;
    }
    Value ret = insertArrPtr(val, 1, NULL, NULL, false, &accessdArr);
    printf("[");
    for (int i = 0; i < val->value.arr.size; i++)
    {
        Value *ptr = val->value.arr.ptr + i;
        switch (ptr->type) {
            case BOOL_VAL:
                if (ptr->value.boolVal == true)
                    printf("TRUE");
                else if (ptr->value.boolVal == false)
                    printf("FALSE");
                break;
            case INT_VAL:
#if defined(_WIN32) && defined(_WIN32_WINNT) && (_WIN32_WINNT <= 0x0501)
                printf("%I64d", (intmax_t)ptr->value.intVal);
#else           
                printf("%jd", (intmax_t)ptr->value.intVal);
#endif
                break;
            case FLOAT_VAL:
                printf("%.17g", ptr->value.floatVal);
                break;
            case STRING_VAL:
                printf("\"%s\"", ptr->value.string.str);
                break;
            case ARR_VAL:
                if ((ret.type == ERR_VAL
                    && ret.value.errVal == VAR_ALREADY_EXIST)
                    || findArrPtr(ptr, &accessdArr))
                    printf("...");
                else
                    printArr(ptr, depth+1);
                break;
        }
        if (i != val->value.arr.size - 1)
            printf(", ");
        else
            printf("]");
    }
}

void printVal(Value val)
{
    switch (val.type) {
        case BOOL_VAL:
            if (val.value.boolVal == true)
                printf("TRUE");
            else if (val.value.boolVal == false)
                printf("FALSE");
            break;
        case INT_VAL:
#if defined(_WIN32) && defined(_WIN32_WINNT) && (_WIN32_WINNT <= 0x0501)
            printf("%I64d", (intmax_t)val.value.intVal);
#else           
            printf("%jd", (intmax_t)val.value.intVal);
#endif
            break;
        case FLOAT_VAL:
            printf("%.17g", val.value.floatVal);
            break;
        case STRING_VAL:
            printf("%s", val.value.string.str);
            break;
        case ARR_VAL:
            printArr(&val, 0);
            free_arr_list(&accessdArr);
            break;
        case FD_VAL:
            printf("FD: %p", val.value.fd_val);
            break;
        case MEM_VAL:
#if defined(_WIN32) && defined(_WIN32_WINNT) && (_WIN32_WINNT <= 0x0501)
            printf("Addr: %p, Size: %I64d", val.value.memVal.ptr, (intmax_t)val.value.memVal.size);
#else
            printf("Addr: %p, Size: %jd", val.value.memVal.ptr, (intmax_t)val.value.memVal.size);
#endif
            break;
    }
}

void putChar(Value val)
{
    switch (val.type) {
        case BOOL_VAL:
            putchar(val.value.boolVal);
            break;
        case INT_VAL:
            putchar(val.value.intVal);
            break;
        case FLOAT_VAL:
            putchar(val.value.floatVal);
            break;
        case STRING_VAL:
            putchar(val.value.string.str[0]);
            break;
        case ARR_VAL:
            for (int i = 0; i < val.value.arr.size; i++)
            {
                Value *ptr = val.value.arr.ptr + i;
                switch (ptr->type) {
                    case BOOL_VAL:
                        putchar(val.value.boolVal);
                        break;
                   case INT_VAL:
                        putchar(val.value.intVal);
                        break;
                    case FLOAT_VAL:
                        putchar(val.value.floatVal);
                        break;
                    case STRING_VAL:
                        putchar(val.value.string.str[0]);
                        break;
                }
            }
    }
}

Value evalLine(ParseTreeNode *node)
{
    ParseTreeNode *statement = node->children[node->childCount-1];
    switch (statement->type) {
        case LET:
            return evalLet(statement);
        case DIM:
            return evalDim(statement);
        case MALLOC:
            return evalMalloc(statement);
        case PRINT:
            return evalPrint(statement);
        case IF:
            return evalIf(statement);
        case ELIF:
            return evalElif(statement);
        case ELSE:
            return evalElse(statement);
        case FI:
            return evalFi(statement);
        case FOR:
            return evalFor(statement);
        case NEXT:
            return evalNext(statement);
        case DO_WHILE:
            return evalDoWhile(statement);
        case DONE:
            return evalDone(statement);
        case BREAK_WHILE:
            return evalBreakWhile(statement);
        case BREAK_FOR:
            return evalBreakFor(statement);
        case GOTO:
            return evalGoto(statement);
        case PUTCHAR:
            return evalPutChar(statement);
        case SLEEP:
            return evalSleep(statement);
        case CLEAR:
            return evalClear(statement);
        case HOME:
            return evalHome(statement);
        case FREE:
            return evalFree(statement);
        case DEL:
            return evalDel(statement);
        case MFREE:
            return evalMfree(statement);
        case FUN:
            return evalFun(statement);
        case RETURN:
            return evalReturn(statement);
        case END_FUN:
            return evalEndFun(statement);
        case CALL:
            return evalCall(statement);
        case GC:
            return evalGc(statement);
        case END:
            return evalEnd(statement);
        default:
            ERR("unknown statement", UNKNOWN_STATEMENT);
    }
}

Value evalLet(ParseTreeNode *node)
{
    char *name = node->children[0]->token->lexeme;
    if (node->children[0]->childCount == 0
        || node->children[0]->children[0] == NULL) {
        char *name = node->children[0]->token->lexeme;
        Value v = evalExpr(node->children[2]);
        ERR_RETURN_EVAL(v);
        if (v.type == MEM_VAL) {
            ERR("can't assign MEM_VAR to a new variable", ERR_VAL_NULL);
        }
        if (v.type == FUN_VAL) {
            v.is_ref = true;
        }
        if (node->token == NULL) {
            Value ret = modVar(name, v);
            pc++;
            return ret;
        } else {
            Value ret =  insertVar(name, v, (in_fun ? &local : &global));
            pc++;
            return ret;
        }
        pc++;
        return v;
    } else {
        Value id = retriveVar(name);
        ERR_RETURN_EVAL(id);
        if (id.type != ARR_VAL)
            ERR("not an array", INCOMPATIBLE_TYPES);
        int i = 0;
        int cnt = node->children[0]->childCount;
        Value index_val = evalExpr(node->children[0]->children[i]);
        ERR_RETURN_EVAL(index_val);
        if (index_val.type != INT_VAL)
            ERR("index has to be INT type", INCOMPATIBLE_TYPES);
        int index = index_val.value.intVal;
        if (index >= id.value.arr.size || index < 0)
            ERR("index out of range", INDEX_OUT_OF_RANGE);
        Value v = evalExpr(node->children[2]);
        ERR_RETURN_EVAL(v);
        if (v.type == MEM_VAL) {
            ERR("can't assign MEM_VAR to an array", ERR_VAL_NULL);
        }
        Value *base = id.value.arr.ptr;
        Value *ptr = base + index;
        i++;
        while (i < cnt) {
            if (ptr->type != ARR_VAL)
                ERR("not an array", INCOMPATIBLE_TYPES);
            Value index_val = evalExpr(node->children[0]->children[i]);
            ERR_RETURN_EVAL(index_val);
            if (index_val.type != INT_VAL)
                ERR("index has to be INT type", INCOMPATIBLE_TYPES);
            int index = index_val.value.intVal;
            if (index >= ptr->value.arr.size || index < 0)
                ERR("index out of range", INDEX_OUT_OF_RANGE);
            base = ptr->value.arr.ptr;
            ptr = base + index;
            i++;
        }
        ptr->type = v.type;
        ptr->value = v.value;
        pc++;
        return v;
    }
}

// Allocate and register a zeroed array, then bind it to a variable.
Value evalDim(ParseTreeNode *node)
{
    Value v;
    Value oldV;
    char *name = node->children[0]->token->lexeme;
    NO_BUILT_IN_NAMES;
    v.type = ARR_VAL;
    if (node->children[0]->childCount == 0
        || node->children[0]->children[0] == NULL) {
        ERR("DIM requries a size", ERR_VAL_NULL);
    }
    Value size = evalExpr(node->children[0]->children[0]);
    if (size.type != INT_VAL)
        ERR("size has to be INT type", INCOMPATIBLE_TYPES);
    if (size.value.intVal <= 0) {
        ERR("array size can't be zero", ERR_VAL_NULL);
    }
    if (findVar(name)
        && !IS_ERR((oldV = retriveVar(name))) && oldV.type == ARR_VAL) {
        //todo: handle resize
        ERR("already defined", ERR_VAL_NULL);
        Value *tmp = (Value *)realloc(oldV.value.arr.ptr,
                    size.value.intVal * sizeof(Value));
        if (tmp == NULL)
            ERR("out of memory", OUT_OF_MEMORY);
        v.value.arr.ptr = tmp;
        if (oldV.value.arr.size < size.value.intVal) {
            memset(v.value.arr.ptr + oldV.value.arr.size, 0,
                    (size.value.intVal - oldV.value.arr.size) * sizeof(Value));
            for (int i = 0; i < (size.value.intVal - oldV.value.arr.size); i++) {
                //printf("f\n");
                (v.value.arr.ptr + oldV.value.arr.size + i)->type = INT_VAL;
            }
        }
        v.value.arr.size = size.value.intVal;
        pc++;
        return modVar(name, v);
    }
    v.value.arr.refcnt = 1;
    v.value.arr.ptr = (Value *)calloc(size.value.intVal, sizeof(Value));
    if (v.value.arr.ptr == NULL)
        ERR("out of memory", OUT_OF_MEMORY);
    v.value.arr.size = size.value.intVal;
    v.value.arr.is_new = true;
    v.value.arr.reg = insertArrPtr(
        v.value.arr.ptr,
        v.value.arr.size,
        NULL,
        NULL,
        false,
        &arrPtrList
    ).value.pointer;
    for (int i = 0; i < size.value.intVal; i++) {
        v.value.arr.ptr[i].type = INT_VAL;
    }
    pc++;
    return insertVar(name, v, (in_fun ? &local : &global));
}

Value evalMalloc(ParseTreeNode *node)
{
    Value v;
    Value oldV;
    char *name = node->children[0]->token->lexeme;
    NO_BUILT_IN_NAMES;
    v.type = MEM_VAL;
    if (node->children[0]->childCount == 0
        || node->children[0]->children[0] == NULL) {
        ERR("require size", ERR_VAL_NULL);
    }
    Value size = evalExpr(node->children[0]->children[0]);
    if (size.type != INT_VAL)
        ERR("size has to be INT type", INCOMPATIBLE_TYPES);
    if (size.value.intVal <= 0) {
        ERR("array size can't be zero", ERR_VAL_NULL);
    }
    if (findVar(name)) {
        ERR("already defined", ERR_VAL_NULL);
    }
    v.value.memVal.ptr = (Value *)calloc(size.value.intVal, 1);
    if (v.value.arr.ptr == NULL)
        ERR("out of memory", OUT_OF_MEMORY);
    v.value.memVal.size = size.value.intVal;
    pc++;
    return insertVar(name, v, (in_fun ? &local : &global));
}

Value evalPrint(ParseTreeNode *node)
{
    Value ret;
    ParseTreeNode *list = node->children[0];
    int cnt = list->childCount;
    for (int i = 0; i < cnt; i++) {
        ret = evalExpr(list->children[i]);
        if (IS_ERR(ret))
            ERR("eval err", ret.value.errVal);
        printVal(ret);
    }
    pc++;
    return ret;
}

Value evalPutChar(ParseTreeNode *node)
{
    Value ret;
    ParseTreeNode *list = node->children[0];
    int cnt = list->childCount;
    for (int i = 0; i < cnt; i++) {
        ret = evalExpr(list->children[i]);
        if (IS_ERR(ret))
            ERR("eval err", ret.value.errVal);
        putChar(ret);
    }
    pc++;
    return ret;
}

Value evalIf(ParseTreeNode *node)
{
    if (node->childCount == 1) {
        ParseTreeNode *expr = node->children[0];
        if (!in_fun) {
            Value frame = {
                .type = IF_FRAME,
                .value.ifFrame = {
                    .entry = pc,
                    .state = IF_SKIP_ELSE,
                },
            };
            push(&shadow_st, frame);
        }
        if (if_state == IF_EXPECTING_ELSE_OR_FI
            || if_state == IF_EXPECTING_FI || while_skip || for_skip) {
            Value frame = {
                .type = IF_FRAME,
                .value.ifFrame = {
                    .entry = pc,
                    .state = IF_EXPECTING_FI,
                },
            };
            if_state = IF_EXPECTING_FI;
            push(&if_st, frame);
            pc++;
            return DEF_VAL;
        }
        if (pc < 0) {
            return DEF_VAL;
        }
        Value v = evalExpr(expr);
        bool flag = false;
        enum ValueType t = v.type;
        switch (t) {
            case BOOL_VAL:
                flag = v.value.boolVal;
                break;
            case INT_VAL:
                flag = v.value.intVal;
                break;
            case FLOAT_VAL:
                flag = v.value.floatVal;
                break;
            default:
                ERR("incompatible types", INCOMPATIBLE_TYPES);
        }
        if (flag) {
            Value frame = {
                .type = IF_FRAME,
                .value.ifFrame = {
                    .entry = pc,
                    .state = IF_SKIP_ELSE,
                },
            };
            if_state = IF_SKIP_ELSE;
            push(&if_st, frame);
        } else {
            Value frame = {
                .type = IF_FRAME,
                .value.ifFrame = {
                    .entry = pc,
                    .state = IF_EXPECTING_ELSE_OR_FI
                },
            };
            if_state = IF_EXPECTING_ELSE_OR_FI;
            push(&if_st, frame);
        }
        pc++;
        return v;
    }
    else if (node->childCount == 2) {
        ParseTreeNode *expr = node->children[0];
        ParseTreeNode *line = node->children[1];
        Value v = evalExpr(expr);
        bool flag = false;
        enum ValueType t = v.type;
        switch (t) {
            case BOOL_VAL:
                flag = v.value.boolVal;
                break;
            case INT_VAL:
                flag = v.value.intVal;
                break;
            case FLOAT_VAL:
                flag = v.value.floatVal;
                break;
            default:
                ERR("incompatible types", INCOMPATIBLE_TYPES);
        }
        if (flag) {
            pc = lineNum_to_pc(line->token->literal.intValue);
            if (pc == -1)
                expectedLineNum = line->token->literal.intValue;
            else {
                if (in_fun) {
                    if (cur_fun->shadow_st[pc].size >= 0) {
                        copy_stack(&cur_fun->shadow_st[pc], &if_st);
                        //copy_stack(&if_st, &shadow_st);
                        if (if_st.size > 0)
                            if_state = if_st.st[if_st.size-1].value.ifFrame.state;
                        else
                            if_state = IF_BEFORE;
                    }
                } else {
                    if (prog.shadow_st[pc].size >= 0) {
                        copy_stack(&prog.shadow_st[pc], &if_st);
                        copy_stack(&if_st, &shadow_st);
                        if (if_st.size > 0)
                            if_state = if_st.st[if_st.size-1].value.ifFrame.state;
                        else
                            if_state = IF_BEFORE;
                    }
                }
            }
        }
        else
            pc++;
        return v;
    }
}

Value evalElif(ParseTreeNode *node)
{
    if (!in_fun) {
        Value top = peek(&shadow_st);
        if (top.type != IF_FRAME)
            ERR("not in a if statement", INCOMPATIBLE_TYPES);
        Value frame = {
            .type = IF_FRAME,
            .value.ifFrame = {
                .entry = pc,
                .state = IF_IN_ELIF,
            },
        };
        pop(&shadow_st);
        push(&shadow_st, frame);
    }
    if (pc < 0) {
        return DEF_VAL;
    }
    Value top = peek(&if_st);
    if (top.type != IF_FRAME)
        ERR("not in a if statement", INCOMPATIBLE_TYPES);
    switch (top.value.ifFrame.state) {
        case IF_BEFORE:
        case IF_CONT:
            ERR("not in a IF statement", ERR_VAL_NULL);
        case IF_IN_ELIF:
        case IF_SKIP_ELSE: {
            Value frame = {
                .type = IF_FRAME,
                .value.ifFrame = {
                    .entry = top.value.ifFrame.entry,
                    .state = IF_EXPECTING_FI
                },
            };
            if_state = IF_EXPECTING_FI;
            pop(&if_st);
            push(&if_st, frame);
            break;
        }
        case IF_EXPECTING_ELSE_OR_FI: {
            ParseTreeNode *expr = node->children[0];
            Value v = evalExpr(expr);
            bool flag = false;
            enum ValueType t = v.type;
            switch (t) {
                case BOOL_VAL:
                    flag = v.value.boolVal;
                    break;
                case INT_VAL:
                    flag = v.value.intVal;
                    break;
                case FLOAT_VAL:
                    flag = v.value.floatVal;
                    break;
                default:
                    ERR("incompatible types", INCOMPATIBLE_TYPES);
            }
            if (flag) {
                Value frame = {
                    .type = IF_FRAME,
                    .value.ifFrame = {
                        .entry = top.value.ifFrame.entry,
                        .state = IF_IN_ELIF
                    },
                };
                if_state = IF_IN_ELIF;
                pop(&if_st);
                push(&if_st, frame);
                break;
            }
        }
        case IF_EXPECTING_FI:
            break;
    }
    pc++;
    return DEF_VAL;
}

Value evalElse(ParseTreeNode *node)
{
    if (!in_fun) {
        Value top = peek(&shadow_st);
        if (top.type != IF_FRAME)
            ERR("not in a if statement", INCOMPATIBLE_TYPES);
        Value frame = {
            .type = IF_FRAME,
            .value.ifFrame = {
                .entry = pc,
                .state = IF_CONT,
            },
        };
        pop(&shadow_st);
        push(&shadow_st, frame);
    }
    if (pc < 0) {
        return DEF_VAL;
    }
    Value top = peek(&if_st);
    if (top.type != IF_FRAME)
        ERR("not in a if statement", INCOMPATIBLE_TYPES);
    switch (top.value.ifFrame.state) {
        case IF_BEFORE:
        case IF_CONT:
            ERR("not in a IF statement", ERR_VAL_NULL);
        case IF_IN_ELIF:
        case IF_SKIP_ELSE: {
                Value frame = {
                    .type = IF_FRAME,
                    .value.ifFrame = {
                        .entry = top.value.ifFrame.entry,
                        .state = IF_EXPECTING_FI
                    },
                };
                if_state = IF_EXPECTING_FI;
                pop(&if_st);
                push(&if_st, frame);
                break;
        }
        case IF_EXPECTING_ELSE_OR_FI: {
            Value frame = {
                .type = IF_FRAME,
                .value.ifFrame = {
                    .entry = top.value.ifFrame.entry,
                    .state = IF_CONT
                },
            };
            if_state = IF_CONT;
            pop(&if_st);
            push(&if_st, frame);
            break;
        }
        case IF_EXPECTING_FI:
            break;
    }
    pc++;
    return DEF_VAL;
}

Value evalFi(ParseTreeNode *node)
{
    if (!in_fun) {
        Value top = peek(&shadow_st);
        if (top.type != IF_FRAME)
            ERR("not in a if statement", INCOMPATIBLE_TYPES);
        pop(&shadow_st);
    }
    if (pc < 0) {
        return DEF_VAL;
    }
    Value top = peek(&if_st);
    if (top.type != IF_FRAME)
        ERR("not in a if statement", INCOMPATIBLE_TYPES);
    Value ret = pop(&if_st);
    if (IS_ERR(ret)) {
        ERR("not in a if statement", ret.value.errVal);
    }
    ret = peek(&if_st);
    if (ret.type != IF_FRAME)
        if_state = IF_BEFORE;
    else
        if_state = ret.value.ifFrame.state;
    pc++;
    return DEF_VAL;
}

Value evalFor(ParseTreeNode *node)
{
    char *id = node->children[0]->token->lexeme;
    {
        if (__unlikely(if_state == IF_EXPECTING_ELSE_OR_FI
		    || if_state == IF_EXPECTING_FI) || while_skip || for_skip) {
            Value ctx = {
                .type = FOR_CTX,
                .value.forCtx = {
                    .identi = id,
                    .pc = pc,
                    .next = -1,
                    .skip = for_skip,
                    .step.intStep = 0
                },
            };
            for_skip = true;
            ERR_RETURN_EVAL(push(&for_st, ctx));
            pc++;
            return DEF_VAL;
        }
    }
    Value from = evalExpr(node->children[2]);
    ERR_RETURN_EVAL(from);
    Value to = evalExpr(node->children[3]);
    if (from.type != INT_VAL || to.type != INT_VAL)
        ERR("not a integer", INCOMPATIBLE_TYPES);
    Value step;
    if (node->childCount == 5) {
        step = evalExpr(node->children[4]);
        ERR_RETURN_EVAL(step);
        if (step.type != INT_VAL)
            ERR("not a integer", INCOMPATIBLE_TYPES);
        if (step.value.intVal == 0) {
            ERR("setp can't be zero", ERR_VAL_NULL);
        }
    } else {
        step = (Value) {
            .type = INT_VAL,
            .value.intVal = 1,
        };
    }
    Value ctx = {
        .type = FOR_CTX,
        .value.forCtx = {
            .identi = id,
            .pc = pc,
            .next = -1,
            .skip = for_skip,
            .step.intStep = step.value.intVal,
        },
    };
    Value top = peek(&for_st);
    // not in a for loop
    if (top.type == ERR_VAL
        && top.value.errVal == STACK_UNDERFLOW) {
        ERR_RETURN_EVAL(push(&for_st, ctx));
        insertVar(id, from, (in_fun ? &local : &global));
        if (__unlikely(if_state == IF_EXPECTING_ELSE_OR_FI
		    || if_state == IF_EXPECTING_FI) || while_skip || for_skip) {
            for_skip = true;
            pc++;
            return DEF_VAL;
        }
        else if ((step.value.intVal > 0 && to.value.intVal < from.value.intVal) ||
                 (step.value.intVal < 0 && to.value.intVal > from.value.intVal)) {
            for_skip = true;
            pc++;
            return DEF_VAL;
        }
        pc++;
    }
    // in a for loop
    else if (__likely(top.type == FOR_CTX)) {
        // same loop
        if (__likely(top.value.forCtx.pc == pc)) {
            if (__likely(strcasecmp(top.value.forCtx.identi, id) == 0)) {
                Value curVar = retriveVar(top.value.forCtx.identi);
                if (__unlikely((curVar.value.intVal > from.value.intVal
                                     && curVar.value.intVal > to.value.intVal)
                                     || (curVar.value.intVal < from.value.intVal
                                     && curVar.value.intVal < to.value.intVal))) {
                    pc = top.value.forCtx.next;
                    pop(&for_st);
                } else {
                    pc++;
                }
            } else {
                ERR("stack error", ERR_VAL_NULL);
            }
        } else {
            //different loop
            ERR_RETURN_EVAL(push(&for_st, ctx));
            insertVar(id, from, (in_fun ? &local : &global));
            if (__unlikely(if_state == IF_EXPECTING_ELSE_OR_FI
		        || if_state == IF_EXPECTING_FI) || while_skip || for_skip) {
                for_skip = true;
                pc++;
                return DEF_VAL;
            }
            else if ((step.value.intVal > 0 && to.value.intVal < from.value.intVal) ||
                 (step.value.intVal < 0 && to.value.intVal > from.value.intVal)) {
                for_skip = true;
                pc++;
                return DEF_VAL;
            }
            pc++;
        }
    } else {
        // not in a for loop
        ERR_RETURN_EVAL(push(&for_st,ctx));
        insertVar(id, from, (in_fun ? &local : &global));
        if (__unlikely(if_state == IF_EXPECTING_ELSE_OR_FI
		    || if_state == IF_EXPECTING_FI) || while_skip || for_skip) {
            for_skip = true;
            pc++;
            return DEF_VAL;
        }
        else if ((step.value.intVal > 0 && to.value.intVal < from.value.intVal) ||
                 (step.value.intVal < 0 && to.value.intVal > from.value.intVal)) {
            for_skip = true;
            pc++;
            return DEF_VAL;
        }
        pc++;
    }
    return step;
}

Value evalNext(ParseTreeNode *node)
{
    if (for_skip) {
        Value top = peek(&for_st);
        if (top.type != FOR_CTX)
            ERR("not in a for loop", ERR_VAL_NULL);
        char *id = node->children[0]->token->lexeme;
        if (__unlikely(strcasecmp(top.value.forCtx.identi, id) != 0))
            ERR("iterator does not match", ERR_VAL_NULL);
        for_skip = top.value.forCtx.skip;
        ERR_RETURN_EVAL(pop(&for_st));
        pc++;
        return top;
    }
    Value top = peek(&for_st);
    if (top.type != FOR_CTX)
        ERR("not in a for loop", ERR_VAL_NULL);
    char *id = node->children[0]->token->lexeme;
    if (__unlikely(strcasecmp(top.value.forCtx.identi, id) != 0))
        ERR("iterator does not match", ERR_VAL_NULL);
    Value v = retriveVar(id);
    ERR_RETURN_EVAL(v);
    Value newVar = {
        .type = INT_VAL,
        .value.intVal = v.value.intVal + top.value.forCtx.step.intStep,
    };
    modVar(id, newVar);
    if (top.value.forCtx.next == -1) {
        ERR_RETURN_EVAL(pop(&for_st));
        top.value.forCtx.next = pc + 1;
        ERR_RETURN_EVAL(push(&for_st, top));
    }
    pc = top.value.forCtx.pc;
    return newVar;
}

Value evalDoWhile(ParseTreeNode *node)
{
    Value frame;
    frame.type = WHILE_CTX;
    frame.value.whileCtx.start = pc;
    Value top = peek(&while_st);
    if (__unlikely(if_state == IF_EXPECTING_ELSE_OR_FI
		|| if_state == IF_EXPECTING_FI) || while_skip || for_skip) {
        if (top.type == WHILE_CTX && top.value.whileCtx.start == pc) {
            while_skip = true;
            pc++;
            return DEF_VAL;
        }
        frame.value.whileCtx.skip = true;
        ERR_RETURN_EVAL(push(&while_st, frame));
        pc++;
        return DEF_VAL;
    }
    Value v = evalExpr(node->children[0]);
    ERR_RETURN_EVAL(v);
    bool f;
    switch (v.type) {
        case BOOL_VAL:
            f = v.value.boolVal;
            break;
        case INT_VAL:
            f = (bool)v.value.intVal;
            break;
        case FLOAT_VAL:
            f = (bool)v.value.floatVal;
            break;
        default:
            ERR("DO WHILE expected bool, int or float", INCOMPATIBLE_TYPES);
    }
    if (f) {
        frame.value.whileCtx.skip = false;
        while_skip = false;
        if (top.type == WHILE_CTX && top.value.whileCtx.start == pc) {
            pop(&while_st);
        }
        ERR_RETURN_EVAL(push(&while_st, frame));
    } else {
        while_skip = true;
        frame.value.whileCtx.skip = true;
        if (top.type == WHILE_CTX && top.value.whileCtx.start == pc) {
            pop(&while_st);
        }
        ERR_RETURN_EVAL(push(&while_st, frame));
    }
    pc++;
    return DEF_VAL;
}

Value evalDone(ParseTreeNode *node)
{
    Value top = peek(&while_st);
    if (top.type != WHILE_CTX)
        ERR("not in a while loop", ERR_VAL_NULL);
    if (while_skip) {
        pop(&while_st);
        top = peek(&while_st);
        if (top.type == WHILE_CTX) {
            while_skip = top.value.whileCtx.skip;
        } else {
            while_skip = false;
        }
        pc++;
        return DEF_VAL;
    } else {
        pc = top.value.whileCtx.start;
        return DEF_VAL;
    }
}

Value evalBreakWhile(ParseTreeNode *node)
{
    Value top = peek(&while_st);
    if (top.type == WHILE_CTX) {
        while_skip = true;
        while_st.st[while_st.size - 1].value.whileCtx.skip = true;
    } else {
        ERR("not in a while loop", ERR_VAL_NULL);
    }
    pc++;
    return DEF_VAL;
}

Value evalBreakFor(ParseTreeNode *node)
{
    Value top = peek(&for_st);
    if (top.type == FOR_CTX) {
        for_skip = true;
        // Preserve the enclosing skip state that NEXT restores on exit.
    } else {
        ERR("not in a for loop", ERR_VAL_NULL);
    }
    pc++;
    return DEF_VAL;
}

Value evalGoto(ParseTreeNode *node)
{
    pc = lineNum_to_pc(node->children[0]->token->literal.intValue);
    if (pc == -1)
        expectedLineNum = node->children[0]->token->literal.intValue;
    else {
        if (in_fun) {
            if (cur_fun->shadow_st[pc].size >= 0) {
                copy_stack(&cur_fun->shadow_st[pc], &if_st);
                //copy_stack(&if_st, &shadow_st);
                if (if_st.size > 0)
                    if_state = if_st.st[if_st.size-1].value.ifFrame.state;
                else
                    if_state = IF_BEFORE;
            }
        } else {
            if (prog.shadow_st[pc].size >= 0) {
                copy_stack(&prog.shadow_st[pc], &if_st);
                copy_stack(&if_st, &shadow_st);
                if (if_st.size > 0)
                    if_state = if_st.st[if_st.size-1].value.ifFrame.state;
                else
                    if_state = IF_BEFORE;
            }
        }
    }
    return DEF_VAL;
}

Value evalSleep(ParseTreeNode *node)
{
    Value t = evalExpr(node->children[0]);
    if (t.type == INT_VAL) {
        usleep(t.value.intVal);
    }
    else if (t.type == FLOAT_VAL) {
        usleep((int)t.value.floatVal);
    }
    else {
        ERR("incompatible types", INCOMPATIBLE_TYPES);
    }
    pc++;
    return t;
}

Value evalClear(ParseTreeNode *node)
{
    printf("\33[H\33[2J");
    pc++;
    return DEF_VAL;
}

Value evalHome(ParseTreeNode *node)
{
    printf("\033[H");
    pc++;
    return DEF_VAL;
}

// Execute GC: mark roots, classify stale references, sweep, then clear aliases.
Value evalGc(ParseTreeNode *node)
{
    mark_reachable(NULL, false);
    mark_stale(NULL, false);
    gc();
    del_freed_arr_pointer_in_var();
    pc++;
    return DEF_VAL;
}

Value evalEnd(ParseTreeNode *node)
{
    is_exit = true;
    pc++;
    return DEF_VAL;
}

// Execute FREE by excluding the target from marking, sweeping, and clearing aliases.
Value evalFree(ParseTreeNode *node)
{
    char *name = node->children[0]->token->lexeme;
    NO_BUILT_IN_NAMES;
    if (node->children[0]->childCount == 0
        || node->children[0]->children[0] == NULL) {
        char *name = node->children[0]->token->lexeme;
        Value v = retriveVar(name);
        if (v.type == ARR_VAL) {
            mark_reachable(v.value.arr.ptr, arg_depth > 0);
            mark_stale(v.value.arr.ptr, arg_depth > 0);
            //free_arr(v.value.arr.ptr, v.value.arr.size);
            gc();
            del_freed_arr_pointer_in_var();
        } else {
            ERR("not an array", INCOMPATIBLE_TYPES);
        }
        modVar(name, DEF_VAL);
    } else {
        Value id = retriveVar(name);
        ERR_RETURN_EVAL(id);
        if (id.type != ARR_VAL)
            ERR("not an array", INCOMPATIBLE_TYPES);
        int i = 0;
        int cnt = node->children[0]->childCount;
        Value index_val = evalExpr(node->children[0]->children[i]);
        ERR_RETURN_EVAL(index_val);
        if (index_val.type != INT_VAL)
            ERR("index has to be INT type", INCOMPATIBLE_TYPES);
        int index = index_val.value.intVal;
        if (index >= id.value.arr.size || index < 0)
            ERR("index out of range", INDEX_OUT_OF_RANGE);
        Value *base = id.value.arr.ptr;
        Value *ptr = base + index;
        i++;
        while (i < cnt) {
            if (ptr->type != ARR_VAL)
                ERR("not an array", INCOMPATIBLE_TYPES);
            Value index_val = evalExpr(node->children[0]->children[i]);
            ERR_RETURN_EVAL(index_val);
            if (index_val.type != INT_VAL)
                ERR("index has to be INT type", INCOMPATIBLE_TYPES);
            int index = index_val.value.intVal;
            if (index >= ptr->value.arr.size || index < 0)
                ERR("index out of range", INDEX_OUT_OF_RANGE);
            base = ptr->value.arr.ptr;
            ptr = base + index;
            i++;
        }
        if (ptr->type != ARR_VAL)
            ERR("not an array", INCOMPATIBLE_TYPES);
        mark_reachable(ptr->value.arr.ptr, arg_depth > 0);
        mark_stale(ptr->value.arr.ptr, arg_depth > 0);
        //free_arr(ptr->value.arr.ptr, ptr->value.arr.size);
        gc();
        del_freed_arr_pointer_in_var();
        if (findArrPtr(base, &arrPtrList)) {
            ptr->type = INT_VAL;
            ptr->value.intVal = 0;
        }
    }
    pc++;
    return DEF_VAL;
}

Value evalFun(ParseTreeNode *node)
{
    if (if_state != IF_BEFORE) {
        ERR("can not define finctions in if blocks",
            ERR_VAL_NULL);
    }
    if (for_st.size > 0) {
        ERR("can not define finctions in for blocks",
            ERR_VAL_NULL);
    }
    char *name = node->children[0]->token->lexeme;
    if (findVar(name) && retriveVar(name).type == FUN_VAL) {
        ERR("already defined", ERR_VAL_NULL);
    }
    NO_BUILT_IN_NAMES;
    if (node->children[0]->childCount == 0
        || node->children[0]->children == NULL) {
        Value fun;
        fun.type = FUN_VAL;
        fun.value.function = calloc(1, sizeof (BasFunction));
        fun.value.function->lineCount = 0;
        fun.value.function->lines = NULL;
        //fun.value.function->local.next = NULL;
        fun.value.function->param_size = 0;
        fun.value.function->shadow_st = NULL;
        def_fun = fun.value.function;
        def_shadow_st.size = 0;
        def_fun_name = name;
    } else {
        Value fun;
        fun.type = FUN_VAL;
        fun.value.function = calloc(1, sizeof (BasFunction));
        fun.value.function->lineCount = 0;
        fun.value.function->lines = NULL;
        //fun.value.function->local.next = NULL;
        fun.value.function->param_size = node->children[0]->childCount;
        fun.value.function->shadow_st = NULL;
        def_fun = fun.value.function;
        def_shadow_st.size = 0;
        def_fun_name = name;
        int i = 0, cnt = node->children[0]->childCount;
        while (i < cnt) {
            /*
            if (IS_ERR(insertVar_strict(node->children[0]->children[i]->token->lexeme, DEF_VAL,
                &fun.value.function->local))) {
                ERR("duplicate param", ERR_VAL_NULL);
            }
            */
            fun.value.function->param = realloc(fun.value.function->param,
                    (i + 1) * sizeof(char *));
            fun.value.function->param[i] = node->children[0]->children[i]->token->lexeme;
            i++;
        }
    }
    in_fun_def = true;
    pc++;
    return DEF_VAL;
}

Value evalEndFun(ParseTreeNode *node)
{
    if (!in_fun_def) {
        ERR("not in an function", ERR_VAL_NULL);
    }
    Value fun;
    fun.type = FUN_VAL;
    fun.value.function = def_fun;
    fun.is_ref = false;
    if (IS_ERR(insertVar(def_fun_name, fun, &global))) {
        ERR("unknown error", ERR_VAL_NULL);
    }
    in_fun_def = false;
    return DEF_VAL;
}

Value evalReturn(ParseTreeNode *node)
{
    if (!in_fun) {
        ERR("not in an function", ERR_VAL_NULL);
    }
    Value ret = evalExpr(node->children[0]);
    if (ret.type == MEM_VAL) {
        ERR("cannot return MEM_VAL", ERR_VAL_NULL);
    }
    is_ret = true;
    pc++;
    return ret;
}

Value evalCall(ParseTreeNode *node)
{
    Value v = evalExpr(node->children[0]);
    if (!IS_ERR(v))
        pc++;
    return v;
}

// Execute DEL by removing a variable binding without directly freeing its array.
Value evalDel(ParseTreeNode *node)
{
    char *name = node->children[0]->token->lexeme;
    NO_BUILT_IN_NAMES;
    if (node->children[0]->childCount == 0
        || node->children[0]->children[0] == NULL) {
        char *name = node->children[0]->token->lexeme;
        Value v = retriveVar(name);
        if (v.type == MEM_VAL) {
            ERR("can not delete MEM_VAL. use MFREE", ERR_VAL_NULL);
        }
        delVar(name);
    } else {
        ERR("can not delete values in an array.", ERR_VAL_NULL);
    }
    pc++;
    return DEF_VAL;
}

Value evalMfree(ParseTreeNode *node)
{
    char *name = node->children[0]->token->lexeme;
    NO_BUILT_IN_NAMES;
    if (node->children[0]->childCount == 0
        || node->children[0]->children[0] == NULL) {
        char *name = node->children[0]->token->lexeme;
        Value v = retriveVar(name);
        if (v.type != MEM_VAL) {
            ERR("expecting a MEM_VAL value", ERR_VAL_NULL);
        }
        free(v.value.memVal.ptr);
        delVar(name);
    } else {
        ERR("can not delete values in an array.", ERR_VAL_NULL);
    }
    pc++;
    return DEF_VAL;
}

Value evalExpr(ParseTreeNode *node)
{
    return evalOrExpr(node);
}

Value evalOrExpr(ParseTreeNode *node)
{
    unsigned int cnt = node->childCount;
    if (cnt == 1) {
        return evalAndExpr(node->children[0]);
    } else {
        Value v = evalAndExpr(node->children[0]);
        ERR_RETURN_EVAL(v);
        if ((v.type == BOOL_VAL && v.value.boolVal == true)
            || (v.type == INT_VAL && v.value.intVal != 0)
            || (v.type == FLOAT_VAL && v.value.floatVal != 0.0)) {
            v.type = BOOL_VAL;
            v.value.boolVal = true;
            return v;
        }
        for (int i = 1; i < cnt; i += 2) {
            if (node->children[i]->type == OR_OP) {
                Value tmp = evalAndExpr(node->children[i+1]);
                ERR_RETURN_EVAL(tmp);
                if ((tmp.type == BOOL_VAL && tmp.value.boolVal == true)
                    || (tmp.type == INT_VAL && tmp.value.intVal != 0)
                    || (tmp.type == FLOAT_VAL && tmp.value.floatVal != 0.0)) {
                    tmp.type = BOOL_VAL;
                    tmp.value.boolVal = true;
                    return tmp;
                }
                enum ValueType t = v.type;
                v.type = BOOL_VAL;
                if (t == BOOL_VAL) {
                    if (tmp.type == BOOL_VAL)
                        v.value.boolVal = (v.value.boolVal || tmp.value.boolVal);
                    else if (tmp.type == INT_VAL)
                        v.value.boolVal = (v.value.boolVal || tmp.value.intVal);
                    else if (tmp.type == FLOAT_VAL)
                            v.value.boolVal = (v.value.boolVal || tmp.value.floatVal);
                    else
                        ERR("incompatible types", INCOMPATIBLE_TYPES);
                }
                else if (t == INT_VAL) {
                    if (tmp.type == BOOL_VAL)
                        v.value.boolVal = (v.value.intVal || tmp.value.boolVal);
                    else if (tmp.type == INT_VAL)
                        v.value.boolVal = (v.value.intVal || tmp.value.intVal);
                    else if (tmp.type == FLOAT_VAL)
                            v.value.boolVal = (v.value.intVal || tmp.value.floatVal);
                    else
                        ERR("incompatible types", INCOMPATIBLE_TYPES);
                }
                else if (t == FLOAT_VAL) {
                    if (tmp.type == BOOL_VAL)
                        v.value.boolVal = (v.value.floatVal || tmp.value.boolVal);
                    else if (tmp.type == INT_VAL)
                        v.value.boolVal = (v.value.floatVal || tmp.value.intVal);
                    else if (tmp.type == FLOAT_VAL)
                            v.value.boolVal = (v.value.floatVal || tmp.value.floatVal);
                    else
                        ERR("incompatible types", INCOMPATIBLE_TYPES);
                } else {
                    ERR("incompatible types", INCOMPATIBLE_TYPES);
                }
            } else {
                ERR("not an or operation", INCOMPATIBLE_TYPES);
            }
        }
        return v;
    }
}

Value evalAndExpr(ParseTreeNode *node)
{
    unsigned int cnt = node->childCount;
    if (cnt == 1) {
        return evalRelExpr(node->children[0]);
    } else {
        Value v = evalRelExpr(node->children[0]);
        ERR_RETURN_EVAL(v);
        if ((v.type == BOOL_VAL && v.value.boolVal == false)
            || (v.type == INT_VAL && v.value.intVal == 0)
            || (v.type == FLOAT_VAL && v.value.floatVal == 0.0)) {
            v.type = BOOL_VAL;
            v.value.boolVal = false;
            return v;
        }
        for (int i = 1; i < cnt; i += 2) {
            if (node->children[i]->type == AND_OP) {
                Value tmp = evalRelExpr(node->children[i+1]);
                ERR_RETURN_EVAL(tmp);
                if ((tmp.type == BOOL_VAL && tmp.value.boolVal == false)
                    || (tmp.type == INT_VAL && tmp.value.intVal == 0)
                    || (tmp.type == FLOAT_VAL && tmp.value.floatVal == 0.0)) {
                    tmp.type = BOOL_VAL;
                    tmp.value.boolVal = false;
                    return tmp;
                }
                enum ValueType t = v.type;
                v.type = BOOL_VAL;
                if (t == BOOL_VAL) {
                    if (tmp.type == BOOL_VAL)
                        v.value.boolVal = (v.value.boolVal && tmp.value.boolVal);
                    else if (tmp.type == INT_VAL)
                        v.value.boolVal = (v.value.boolVal && tmp.value.intVal);
                    else if (tmp.type == FLOAT_VAL)
                            v.value.boolVal = (v.value.boolVal && tmp.value.floatVal);
                    else
                        ERR("incompatible types", INCOMPATIBLE_TYPES);
                }
                else if (t == INT_VAL) {
                    if (tmp.type == BOOL_VAL)
                        v.value.boolVal = (v.value.intVal && tmp.value.boolVal);
                    else if (tmp.type == INT_VAL)
                        v.value.boolVal = (v.value.intVal && tmp.value.intVal);
                    else if (tmp.type == FLOAT_VAL)
                            v.value.boolVal = (v.value.intVal && tmp.value.floatVal);
                    else
                        ERR("incompatible types", INCOMPATIBLE_TYPES);
                }
                else if (t == FLOAT_VAL) {
                    if (tmp.type == BOOL_VAL)
                        v.value.boolVal = (v.value.floatVal && tmp.value.boolVal);
                    else if (tmp.type == INT_VAL)
                        v.value.boolVal = (v.value.floatVal && tmp.value.intVal);
                    else if (tmp.type == FLOAT_VAL)
                            v.value.boolVal = (v.value.floatVal && tmp.value.floatVal);
                    else
                        ERR("incompatible types", INCOMPATIBLE_TYPES);
                } else {
                    ERR("incompatible types", INCOMPATIBLE_TYPES);
                }
            } else {
                ERR("not an add operation", INCOMPATIBLE_TYPES);
            }
        }
        return v;
    }
}

Value evalRelExpr(ParseTreeNode *node)
{
    unsigned int cnt = node->childCount;
    if (cnt == 1) {
        return evalAddExpr(node->children[0]);
    } else {
        Value v = evalAddExpr(node->children[0]);
        ERR_RETURN_EVAL(v);
        for (int i = 1; i < cnt; i += 2) {
            if (node->children[i]->type == EQ || node->children[i]->type == LT
                || node->children[i]->type == GT || node->children[i]->type == LE
                || node->children[i]->type == GE || node->children[i]->type == NE) {
                NodeType t = node->children[i]->type;
                Value tmp = evalAddExpr(node->children[i+1]);
                ERR_RETURN_EVAL(tmp);
                switch (t) {
                    case EQ:
                        if (v.type == BOOL_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.boolVal == tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.boolVal == tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.boolVal == tmp.value.floatVal);
                            else
                                v.value.boolVal = false;
                        }
                        else if (v.type == INT_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.intVal == tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.intVal == tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.intVal == tmp.value.floatVal);
                            else
                                v.value.boolVal = false;
                        }
                         else if (v.type == FLOAT_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.floatVal == tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.floatVal == tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.floatVal == tmp.value.floatVal);
                            else
                                v.value.boolVal = false;
                        } else {
                            v.type = BOOL_VAL;
                            v.value.boolVal = false;
                        }
                        break;
                    case LT:
                        if (v.type == BOOL_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.boolVal < tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.boolVal < tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.boolVal < tmp.value.floatVal);
                            else
                                ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        else if (v.type == INT_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.intVal < tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.intVal < tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.intVal < tmp.value.floatVal);
                            else
                                ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        else if (v.type == FLOAT_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.floatVal < tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.floatVal < tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.floatVal < tmp.value.floatVal);
                            else
                                ERR("incompatible types", INCOMPATIBLE_TYPES);
                        } else {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        break;
                    case GT:
                        if (v.type == BOOL_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.boolVal > tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.boolVal > tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.boolVal > tmp.value.floatVal);
                            else
                                ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        else if (v.type == INT_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.intVal > tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.intVal > tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.intVal > tmp.value.floatVal);
                            else
                                ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        else if (v.type == FLOAT_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.floatVal > tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.floatVal > tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.floatVal > tmp.value.floatVal);
                            else
                                ERR("incompatible types", INCOMPATIBLE_TYPES);
                        } else {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        break;
                    case LE:
                        if (v.type == BOOL_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.boolVal <= tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.boolVal <= tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.boolVal <= tmp.value.floatVal);
                            else
                                ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        else if (v.type == INT_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.intVal <= tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.intVal <= tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.intVal <= tmp.value.floatVal);
                            else
                                ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        else if (v.type == FLOAT_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.floatVal <= tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.floatVal <= tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.floatVal <= tmp.value.floatVal);
                            else
                                ERR("incompatible types", INCOMPATIBLE_TYPES);
                        } else {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        break;
                    case GE:
                        if (v.type == BOOL_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.boolVal >= tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.boolVal >= tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.boolVal >= tmp.value.floatVal);
                            else
                                ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        else if (v.type == INT_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.intVal >= tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.intVal >= tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.intVal >= tmp.value.floatVal);
                            else
                                ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        else if (v.type == FLOAT_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.floatVal >= tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.floatVal >= tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.floatVal >= tmp.value.floatVal);
                            else
                                ERR("incompatible types", INCOMPATIBLE_TYPES);
                        } else {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        break;
                    case NE:
                        if (v.type == BOOL_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.boolVal != tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.boolVal != tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.boolVal != tmp.value.floatVal);
                            else
                                v.value.boolVal = true;
                        }
                        else if (v.type == INT_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.intVal != tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.intVal != tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.intVal != tmp.value.floatVal);
                            else
                                v.value.boolVal = true;
                        }
                        else if (v.type == FLOAT_VAL) {
                            v.type = BOOL_VAL;
                            if (tmp.type == BOOL_VAL)
                                v.value.boolVal = (v.value.floatVal != tmp.value.boolVal);
                            else if (tmp.type == INT_VAL)
                                v.value.boolVal = (v.value.floatVal != tmp.value.intVal);
                            else if (tmp.type == FLOAT_VAL)
                                v.value.boolVal = (v.value.floatVal != tmp.value.floatVal);
                            else
                                v.value.boolVal = true;
                        } else {
                            v.type = BOOL_VAL;
                            v.value.boolVal = true;
                        }
                        break;
                    default:
                        ERR("incompatible types", INCOMPATIBLE_TYPES);
                }
            }
        }
        return v;
    }
}

Value evalAddExpr(ParseTreeNode *node)
{
    unsigned int cnt = node->childCount;
    if (cnt == 1) {
        return evalMulExpr(node->children[0]);
    } else {
        Value v = evalMulExpr(node->children[0]);
        ERR_RETURN_EVAL(v);
        for (int i = 1; i < cnt; i += 2) {
            enum ValueType t = v.type;
            if (node->children[i]->type == ADD_OP) {
                Value tmp = evalMulExpr(node->children[i+1]);
                ERR_RETURN_EVAL(tmp);
                v.type = INT_VAL;
                if (t == BOOL_VAL) {
                    if (tmp.type == BOOL_VAL) {
                        if (strcmp(node->children[i]->token->lexeme, "+") == 0)
                            v.value.intVal = (v.value.boolVal + tmp.value.boolVal);
                        else if (strcmp(node->children[i]->token->lexeme, "-") == 0)
                            v.value.intVal = (v.value.boolVal - tmp.value.boolVal);
                    }
                    else if (tmp.type == INT_VAL) {
                        if (strcmp(node->children[i]->token->lexeme, "+") == 0)
                            v.value.intVal = (v.value.boolVal + tmp.value.intVal);
                        else if (strcmp(node->children[i]->token->lexeme, "-") == 0)
                            v.value.intVal = (v.value.boolVal - tmp.value.intVal);
                    }
                    else if (tmp.type == FLOAT_VAL) {
                        v.type = FLOAT_VAL;
                        if (strcmp(node->children[i]->token->lexeme, "+") == 0)
                            v.value.floatVal = (v.value.boolVal + tmp.value.floatVal);
                        else if (strcmp(node->children[i]->token->lexeme, "-") == 0)
                            v.value.floatVal = (v.value.boolVal - tmp.value.floatVal);
                    }
                    else
                        ERR("incompatible types", INCOMPATIBLE_TYPES);
                }
                else if (t == INT_VAL) {
                    if (tmp.type == BOOL_VAL) {
                        if (strcmp(node->children[i]->token->lexeme, "+") == 0)
                            v.value.intVal = (v.value.intVal + tmp.value.boolVal);
                        else if (strcmp(node->children[i]->token->lexeme, "-") == 0)
                            v.value.intVal = (v.value.intVal - tmp.value.boolVal);
                    }
                    else if (tmp.type == INT_VAL) {
                        if (strcmp(node->children[i]->token->lexeme, "+") == 0)
                            v.value.intVal = (v.value.intVal + tmp.value.intVal);
                        else if (strcmp(node->children[i]->token->lexeme, "-") == 0)
                            v.value.intVal = (v.value.intVal - tmp.value.intVal);
                    }
                    else if (tmp.type == FLOAT_VAL) {
                        v.type = FLOAT_VAL;
                        if (strcmp(node->children[i]->token->lexeme, "+") == 0)
                            v.value.floatVal = (v.value.intVal + tmp.value.floatVal);
                        else if (strcmp(node->children[i]->token->lexeme, "-") == 0)
                            v.value.floatVal = (v.value.intVal - tmp.value.floatVal);
                    }
                    else
                        ERR("incompatible types", INCOMPATIBLE_TYPES);
                }
                else if (t == FLOAT_VAL) {
                    v.type = FLOAT_VAL;
                    if (tmp.type == BOOL_VAL) {
                        if (strcmp(node->children[i]->token->lexeme, "+") == 0)
                            v.value.floatVal = (v.value.floatVal + tmp.value.boolVal);
                        else if (strcmp(node->children[i]->token->lexeme, "-") == 0)
                            v.value.floatVal = (v.value.floatVal - tmp.value.boolVal);
                    }
                    else if (tmp.type == INT_VAL) {
                        if (strcmp(node->children[i]->token->lexeme, "+") == 0)
                            v.value.floatVal = (v.value.floatVal + tmp.value.intVal);
                        else if (strcmp(node->children[i]->token->lexeme, "-") == 0)
                            v.value.floatVal = (v.value.floatVal - tmp.value.intVal);
                    }
                    else if (tmp.type == FLOAT_VAL) {
                        if (strcmp(node->children[i]->token->lexeme, "+") == 0)
                            v.value.floatVal = (v.value.floatVal + tmp.value.floatVal);
                        else if (strcmp(node->children[i]->token->lexeme, "-") == 0)
                            v.value.floatVal = (v.value.floatVal - tmp.value.floatVal);
                    }
                    else
                        ERR("incompatible types", INCOMPATIBLE_TYPES);
                } else {
                    ERR("incompatible types", INCOMPATIBLE_TYPES);
                }
            } else {
                ERR("not an add operation", INCOMPATIBLE_TYPES);
            }
        }
        return v;
    }
}

Value evalMulExpr(ParseTreeNode *node)
{
    unsigned int cnt = node->childCount;
    if (cnt == 1) {
        return evalUnary(node->children[0]);
    } else {
        Value v = evalUnary(node->children[0]);
        ERR_RETURN_EVAL(v);
        for (int i = 1; i < cnt; i += 2) {
            if (node->children[i]->type == MUL_OP) {
                enum ValueType t = v.type;
                Value tmp = evalUnary(node->children[i+1]);
                ERR_RETURN_EVAL(tmp);
                v.type = INT_VAL;
                if (t == BOOL_VAL) {
                    if (tmp.type == BOOL_VAL) {
                        if (strcmp(node->children[i]->token->lexeme, "*") == 0)
                            v.value.intVal = (v.value.boolVal * tmp.value.boolVal);
                        else if (strcmp(node->children[i]->token->lexeme, "/") == 0) {
                            if (tmp.value.boolVal == false)
                                ERR("cannot divide by zero", DIVIDE_BY_ZERO);
                            v.value.intVal = (v.value.boolVal / tmp.value.boolVal);
                        }
                        else if (strcmp(node->children[i]->token->lexeme, "%") == 0) {
                            if (tmp.value.boolVal == false)
                                ERR("cannot divide by zero", DIVIDE_BY_ZERO);
                            v.value.intVal = (v.value.boolVal % tmp.value.boolVal);
                        }
                    }
                    else if (tmp.type == INT_VAL) {
                        if (strcmp(node->children[i]->token->lexeme, "*") == 0)
                            v.value.intVal = (v.value.boolVal * tmp.value.intVal);
                        else if (strcmp(node->children[i]->token->lexeme, "/") == 0) {
                            if (tmp.value.intVal == 0)
                                ERR("cannot divide by zero", DIVIDE_BY_ZERO);
                            v.value.intVal = (v.value.boolVal / tmp.value.intVal);
                        }
                        else if (strcmp(node->children[i]->token->lexeme, "%") == 0) {
                            if (tmp.value.intVal == 0)
                                ERR("cannot divide by zero", DIVIDE_BY_ZERO);
                            v.value.intVal = (v.value.boolVal % tmp.value.intVal);
                        }
                    }
                    else if (tmp.type == FLOAT_VAL) {
                        v.type = FLOAT_VAL;
                        if (strcmp(node->children[i]->token->lexeme, "*") == 0)
                            v.value.floatVal = (v.value.boolVal * tmp.value.floatVal);
                        else if (strcmp(node->children[i]->token->lexeme, "/") == 0) {
                            if (tmp.value.floatVal == 0.0)
                                ERR("cannot divide by zero", DIVIDE_BY_ZERO);
                            v.value.floatVal = (v.value.boolVal / tmp.value.floatVal);
                        }
                        else if (strcmp(node->children[i]->token->lexeme, "%") == 0) {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                    }
                    else
                        ERR("incompatible types", INCOMPATIBLE_TYPES);
                }
                else if (t == INT_VAL) {
                    if (tmp.type == BOOL_VAL) {
                        if (strcmp(node->children[i]->token->lexeme, "*") == 0)
                            v.value.intVal = (v.value.intVal * tmp.value.boolVal);
                        else if (strcmp(node->children[i]->token->lexeme, "/") == 0) {
                            if (tmp.value.boolVal == false)
                                ERR("cannot divide by zero", DIVIDE_BY_ZERO);
                            v.value.intVal = (v.value.intVal / tmp.value.boolVal);
                        }
                         else if (strcmp(node->children[i]->token->lexeme, "%") == 0) {
                            if (tmp.value.boolVal == false)
                                ERR("cannot divide by zero", DIVIDE_BY_ZERO);
                            v.value.intVal = (v.value.intVal % tmp.value.boolVal);
                        }
                    }
                    else if (tmp.type == INT_VAL) {
                        if (strcmp(node->children[i]->token->lexeme, "*") == 0)
                            v.value.intVal = (v.value.intVal * tmp.value.intVal);
                        else if (strcmp(node->children[i]->token->lexeme, "/") == 0) {
                            if (tmp.value.intVal == 0)
                                ERR("cannot divide by zero", DIVIDE_BY_ZERO);
                            v.value.intVal = (v.value.intVal / tmp.value.intVal);
                        }
                        else if (strcmp(node->children[i]->token->lexeme, "%") == 0) {
                            if (tmp.value.intVal == 0)
                                ERR("cannot divide by zero", DIVIDE_BY_ZERO);
                            v.value.intVal = (v.value.intVal % tmp.value.intVal);
                        }
                    }
                    else if (tmp.type == FLOAT_VAL) {
                        v.type = FLOAT_VAL;
                        if (strcmp(node->children[i]->token->lexeme, "*") == 0)
                            v.value.floatVal = (v.value.intVal * tmp.value.floatVal);
                        else if (strcmp(node->children[i]->token->lexeme, "/") == 0) {
                            if (tmp.value.floatVal == 0.0)
                                ERR("cannot divide by zero", DIVIDE_BY_ZERO);
                            v.value.floatVal = (v.value.intVal / tmp.value.floatVal);
                        }
                        else if (strcmp(node->children[i]->token->lexeme, "%") == 0)
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                    }
                    else
                        ERR("incompatible types", INCOMPATIBLE_TYPES);
                }
                else if (t == FLOAT_VAL) {
                    v.type = FLOAT_VAL;
                    if (strcmp(node->children[i]->token->lexeme, "%") == 0)
                        ERR("incompatible types", INCOMPATIBLE_TYPES);
                    if (tmp.type == BOOL_VAL) {
                        if (strcmp(node->children[i]->token->lexeme, "*") == 0)
                            v.value.floatVal = (v.value.floatVal * tmp.value.boolVal);
                        else if (strcmp(node->children[i]->token->lexeme, "/") == 0) {
                            if (tmp.value.boolVal == false)
                                ERR("cannot divide by zero", DIVIDE_BY_ZERO);
                            v.value.floatVal = (v.value.floatVal / tmp.value.boolVal);
                        }
                    }
                    else if (tmp.type == INT_VAL) {
                        if (strcmp(node->children[i]->token->lexeme, "*") == 0)
                            v.value.floatVal = (v.value.floatVal * tmp.value.intVal);
                        else if (strcmp(node->children[i]->token->lexeme, "/") == 0) {
                            if (tmp.value.intVal == 0)
                                ERR("cannot divide by zero", DIVIDE_BY_ZERO);
                            v.value.floatVal = (v.value.floatVal / tmp.value.intVal);
                        }
                    }
                    else if (tmp.type == FLOAT_VAL) {
                        if (strcmp(node->children[i]->token->lexeme, "*") == 0)
                            v.value.floatVal = (v.value.floatVal * tmp.value.floatVal);
                        else if (strcmp(node->children[i]->token->lexeme, "/") == 0) {
                            if (tmp.value.floatVal == 0.0)
                                ERR("cannot divide by zero", DIVIDE_BY_ZERO);
                            v.value.floatVal = (v.value.floatVal / tmp.value.floatVal);
                        }
                    }
                    else
                        ERR("incompatible types", INCOMPATIBLE_TYPES);
                } else {
                    ERR("incompatible types", INCOMPATIBLE_TYPES);
                }
            }
        }
        return v;
    }
}

Value evalUnary(ParseTreeNode *node)
{
    unsigned int cnt = node->childCount;
    if (cnt == 1) {
        return evalPrimary(node->children[0]);
    }
    else if (cnt == 2) {
        Value v = evalPrimary(node->children[1]);
        ERR_RETURN_EVAL(v);
        enum ValueType t = v.type;
        if (node->children[0]->type == UNARY_OP) {
            if (strcmp(node->children[0]->token->lexeme, "+") == 0) {
                v.type = INT_VAL;
                if (t == BOOL_VAL)
                    v.value.intVal = +v.value.boolVal;
                else if (t == INT_VAL)
                    v.value.intVal = +v.value.intVal;
                else if (t == FLOAT_VAL) {
                    v.type = FLOAT_VAL;
                    v.value.floatVal = +v.value.floatVal;
                }
                else
                    ERR("incompatible types", INCOMPATIBLE_TYPES);
            }
            else if (strcmp(node->children[0]->token->lexeme, "-") == 0) {
                v.type = INT_VAL;
                if (t == BOOL_VAL)
                    v.value.intVal = -v.value.boolVal;
                else if (t == INT_VAL)
                    v.value.intVal = -v.value.intVal;
                else if (t == FLOAT_VAL) {
                    v.type = FLOAT_VAL;
                    v.value.floatVal = -v.value.floatVal;
                }
                else
                    ERR("incompatible types", INCOMPATIBLE_TYPES);
            }
            else if (strcasecmp(node->children[0]->token->lexeme, "NOT") == 0) {
                v.type = BOOL_VAL;
                if (t == BOOL_VAL)
                    v.value.boolVal = !v.value.boolVal;
                else if (t == INT_VAL)
                    v.value.boolVal = !v.value.intVal;
                else if (t == FLOAT_VAL) {
                    v.value.boolVal = !v.value.floatVal;
                }
                else
                    ERR("incompatible types", INCOMPATIBLE_TYPES);
            }
            else
                ERR("unknown unary operations", INCOMPATIBLE_TYPES);
        }
        return v;
    }
}

Value evalPrimary(ParseTreeNode *node)
{
    Value v;
    if (node->children[0]->type == INTEGER) {
        v.type = INT_VAL;
        v.value.intVal = node->children[0]->token->literal.intValue;
    }
    else if (node->children[0]->type == _FLOAT) {
        v.type = FLOAT_VAL;
        v.value.floatVal = node->children[0]->token->literal.floatValue;
    }
    else if (node->children[0]->type == STRING) {
        v.type = STRING_VAL;
        v.value.string.str = node->children[0]->token->literal.string;
        v.value.string.len = node->children[0]->token->literal.strlen;
        v.value.string.refcnt = 1;
    }
    else if (node->children[0]->type == OR_EXPR) {
        Value tmp = evalOrExpr(node->children[0]);
        v.type = tmp.type;
        v.value = tmp.value;
    }
    else if (node->children[0]->type == IDENTI) {
        if (node->children[0]->childCount == 0
            || node->children[0]->children[0] == NULL) {
            char *name = node->children[0]->token->lexeme;
            if (name[0] == '&') {
                char *fn = name + 1;
                Value f = retriveVar(fn);
                ERR_RETURN_EVAL(f);
                if (f.type == FUN_VAL) {
                    return f;
                } else {
                    ERR("not a function", INCOMPATIBLE_TYPES);
                }
            }
            Value id = retriveVar(name);
            if (!IS_ERR(id)) {
                goto skip_builtin1;
            }
            switch (toupper((unsigned char)name[0])) {
                case 'A':
                    if (strcasecmp(name, "ARGC") == 0) {
                        v.type = INT_VAL;
                        v.value.intVal = (int64_t)argc_g;
                        return v;
                    }
                    break;

                case 'F':
                    if (strcasecmp(name, "FALSE") == 0) {
                        v.type = BOOL_VAL;
                        v.value.boolVal = false;
                        return v;
                    }
                    break;

                case 'G':
                    if (strcasecmp(name, "GETINT") == 0) {
                        Value v;
                        v.type = INT_VAL;
                        intmax_t input = 0;
#if defined(_WIN32) && defined(_WIN32_WINNT) && (_WIN32_WINNT <= 0x0501)
                        scanf("%I64d", &input);
#else
                        scanf("%jd", &input);
#endif
                        v.value.intVal = (int64_t)input;
                        return v;
                    }
                    else if (strcasecmp(name, "GETCHAR") == 0) {
                        Value v;
                        v.type = INT_VAL;
                        v.value.intVal = getchar();
                        return v;
                    }
                    else if (strcasecmp(name, "GETKEY") == 0) {
#ifndef WIN32
                        struct pollfd pfd = {
                            .fd = STDIN_FILENO,
                            .events = POLLIN
                        };
#endif
                        Value v;
                        v.type = INT_VAL;
                        v.value.intVal = 0;
#ifdef WIN32
                        if (_kbhit())
                            v.value.intVal = _getch();
#else
                        if (!key_mode) enable_key_mode();
                        int ret = poll(&pfd, 1, 0);
                        if (ret > 0 && (pfd.revents & POLLIN)) {
                            unsigned char c;
                            if (read(STDIN_FILENO, &c, 1) == 1)
                                v.value.intVal = c;
                        }
                        if (!key_mode) restore_terminal();
#endif
                        return v;
                    }
                    break;
                case 'O':
                    if (strcasecmp(name, "OS") == 0) {
                        v.type = INT_VAL;
#ifdef __linux
                        v.value.intVal = 0;
#elifdef WIN32
                        v.value.intVal = 1;
#else
                        v.value.intVal = -1;
#endif
                        return v;
                    }
                case 'T':
                    if (strcasecmp(name, "TRUE") == 0) {
                        v.type = BOOL_VAL;
                        v.value.boolVal = true;
                        return v;
                    }
                    break;
            }
            ERR("variable not found", VAR_NOT_FOUND);
skip_builtin1:
            if (id.type == FUN_VAL) {
                Value ret = call(&id, NULL, 0);
                return ret;
            }
            v.type = id.type;
            v.value = id.value;
            if (v.type == ARR_VAL) {
                v.value.arr.is_new = false;
            }
        } else {
            char *name = node->children[0]->token->lexeme;
            Value id = retriveVar(name);
            if (!IS_ERR(id)) {
                goto skip_builtin2;
            }
            if (strcasecmp(name, "NEW") == 0) {
                Value size = evalExpr(node->children[0]->children[0]);
                v.type = ARR_VAL;
                if (size.type != INT_VAL)
                    ERR("size has to be INT type", INCOMPATIBLE_TYPES);
                if (size.value.intVal <= 0) {
                    ERR("array size can't be zero", ERR_VAL_NULL);
                }
                v.value.arr.refcnt = 1;
                v.value.arr.ptr = (Value *)calloc(size.value.intVal, sizeof(Value));
                if (v.value.arr.ptr == NULL)
                    ERR("out of memory", OUT_OF_MEMORY);
                v.value.arr.size = size.value.intVal;
                v.value.arr.is_new = true;
                v.value.arr.reg = 
                    insertArrPtr(
                        v.value.arr.ptr,
                        v.value.arr.size,
                        NULL,
                        NULL,
                        false,
                        &arrPtrList
                    ).value.pointer;
                for (int i = 0; i < size.value.intVal; i++) {
                    v.value.arr.ptr[i].type = INT_VAL;
                }
                return v;
            }
            switch (toupper((unsigned char)name[0])) {
                case 'A':
                    if (strcasecmp(name, "ARGV") == 0) {
                        if (node->children[0]->childCount < 1) {
                            ERR("too few args", ERR_VAL_NULL);
                        }
                        Value index_val = evalExpr(node->children[0]->children[0]);
                        if (index_val.type != INT_VAL) {
                            ERR("index has to be INT", INCOMPATIBLE_TYPES);
                        }
                        int64_t i = index_val.value.intVal;
                        if (i >= argc_g || i < 0) {
                            ERR("index out of range", INDEX_OUT_OF_RANGE);
                        }
                        v.type = STRING_VAL;
                        v.value.string.str = argv_g[i];
                        v.value.string.len = strlen(argv_g[i]);
                        return v;
                    }
                    break;

                case 'B':
                    if (strcasecmp(name, "BAND") == 0) {
                        if (node->children[0]->childCount != 2)
                            ERR("BAND expects two arguments", ERR_VAL_NULL);

                        Value a = evalExpr(node->children[0]->children[0]);
                        ERR_RETURN_EVAL(a);
                        Value b = evalExpr(node->children[0]->children[1]);
                        ERR_RETURN_EVAL(b);

                        if (a.type != INT_VAL || b.type != INT_VAL)
                            ERR("incompatible types", INCOMPATIBLE_TYPES);

                        v.type = INT_VAL;
                        v.value.intVal = a.value.intVal & b.value.intVal;
                        v.is_ref = false;
                        return v;
                    }
                    else if (strcasecmp(name, "BOR") == 0) {
                        if (node->children[0]->childCount != 2)
                            ERR("BOR expects two arguments", ERR_VAL_NULL);

                        Value a = evalExpr(node->children[0]->children[0]);
                        ERR_RETURN_EVAL(a);
                        Value b = evalExpr(node->children[0]->children[1]);
                        ERR_RETURN_EVAL(b);

                        if (a.type != INT_VAL || b.type != INT_VAL)
                            ERR("incompatible types", INCOMPATIBLE_TYPES);

                        v.type = INT_VAL;
                        v.value.intVal = a.value.intVal | b.value.intVal;
                        v.is_ref = false;
                        return v;
                    }
                    else if (strcasecmp(name, "BXOR") == 0) {
                        if (node->children[0]->childCount != 2)
                            ERR("BXOR expects two arguments", ERR_VAL_NULL);

                        Value a = evalExpr(node->children[0]->children[0]);
                        ERR_RETURN_EVAL(a);
                        Value b = evalExpr(node->children[0]->children[1]);
                        ERR_RETURN_EVAL(b);

                        if (a.type != INT_VAL || b.type != INT_VAL)
                            ERR("incompatible types", INCOMPATIBLE_TYPES);

                        v.type = INT_VAL;
                        v.value.intVal = a.value.intVal ^ b.value.intVal;
                        v.is_ref = false;
                        return v;
                    }
                    else if (strcasecmp(name, "BNOT") == 0) {
                        if (node->children[0]->childCount != 1)
                            ERR("BNOT expects one argument", ERR_VAL_NULL);

                        Value a = evalExpr(node->children[0]->children[0]);
                        ERR_RETURN_EVAL(a);

                        if (a.type != INT_VAL)
                            ERR("incompatible types", INCOMPATIBLE_TYPES);

                        v.type = INT_VAL;
                        v.value.intVal = ~a.value.intVal;
                        v.is_ref = false;
                        return v;
                    }
                    break;

                case 'C':
                    if (strcasecmp(name, "COS") == 0) {
                        Value index_val = evalExpr(node->children[0]->children[0]);
                        v.type = FLOAT_VAL;
                        if (index_val.type == FLOAT_VAL) {
                            v.value.floatVal = cos(index_val.value.floatVal);
                        }
                        else if (index_val.type == INT_VAL) {
                            v.value.floatVal = cos(index_val.value.intVal);
                        }
                        else {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        return v;
                    }
                    else if (strcasecmp(name, "COSF") == 0) {
                        Value index_val = evalExpr(node->children[0]->children[0]);
                        v.type = FLOAT_VAL;
                        if (index_val.type == FLOAT_VAL) {
                            v.value.floatVal = cosf(index_val.value.floatVal);
                        }
                        else if (index_val.type == INT_VAL) {
                            v.value.floatVal = cosf(index_val.value.intVal);
                        }
                        else {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        return v;
                    }
                    break;

                case 'E':
                    if (strcasecmp(name, "EXP") == 0) {
                        Value index_val = evalExpr(node->children[0]->children[0]);
                        v.type = FLOAT_VAL;
                        if (index_val.type == FLOAT_VAL) {
                            v.value.floatVal = exp(index_val.value.floatVal);
                        }
                        else if (index_val.type == INT_VAL) {
                            v.value.floatVal = exp(index_val.value.intVal);
                        }
                        else {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        return v;
                    }
                    break;

                case 'F':
                    if (strcasecmp(name, "FLOAT") == 0) {
                        Value index_val = evalExpr(node->children[0]->children[0]);
                        v.type = FLOAT_VAL;
                        if (index_val.type == FLOAT_VAL) {
                            v.value.floatVal = index_val.value.floatVal;
                        }
                        else if (index_val.type == INT_VAL) {
                            v.value.floatVal = (double)index_val.value.intVal;
                        }
                        else if (index_val.type == BOOL_VAL) {
                            v.value.floatVal = (double)index_val.value.boolVal;
                        }
                        else {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        return v;
                    }
                    else if (strcasecmp(name, "FOPEN") == 0) {
                        if (node->children[0]->childCount < 2) {
                            ERR("too few args", ERR_VAL_NULL);
                        }
                        Value path = evalExpr(node->children[0]->children[0]);
                        Value mode = evalExpr(node->children[0]->children[1]);
                        if (mode.type != STRING_VAL) {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }

                        FILE *fd;
                        if (path.type == STRING_VAL) {
                            fd = fopen(path.value.string.str, mode.value.string.str);
                        }
                        else if (path.type == ARR_VAL) {
                            int size = path.value.arr.size;
                            char *p = malloc(size + 1);
                            for (int i = 0; i < size; i++) {
                                Value ch = path.value.arr.ptr[i];
                                if (ch.type != INT_VAL) {
                                    free(p);
                                    ERR("not a path", INCOMPATIBLE_TYPES);
                                }
                                p[i] = (char)ch.value.intVal;
                            }
                            p[size] = '\0';
                            fd = fopen(p, mode.value.string.str);
                            free(p);
                        }
                        else {
                            ERR("not a path", INCOMPATIBLE_TYPES);
                        }

                        v.type = FD_VAL;
                        v.value.fd_val = fd;
                        return v;
                    }
                    else if (strcasecmp(name, "FCLOSE") == 0) {
                        if (node->children[0]->childCount < 1) {
                            ERR("too few args", ERR_VAL_NULL);
                        }

                        Value fd_v = evalExpr(node->children[0]->children[0]);
                        if (fd_v.type != FD_VAL) {
                            ERR("not a file", INCOMPATIBLE_TYPES);
                        }
                        if (fd_v.value.fd_val == NULL) {
                            return DEF_VAL;
                        }

                        FILE *fd = fd_v.value.fd_val;
                        v.type = INT_VAL;
                        v.value.intVal = fclose(fd);
                        return v;
                    }
                    else if (strcasecmp(name, "FREAD") == 0) {
                        if (node->children[0]->childCount < 2) {
                            ERR("too few args", ERR_VAL_NULL);
                        }

                        Value fd_v = evalExpr(node->children[0]->children[0]);
                        Value off_v = evalExpr(node->children[0]->children[1]);

                        if (fd_v.type != FD_VAL) {
                            ERR("not a file", INCOMPATIBLE_TYPES);
                        }
                        if (fd_v.value.fd_val == NULL) {
                            return DEF_VAL;
                        }
                        if (off_v.type != INT_VAL) {
                            ERR("offset is not an integer", INCOMPATIBLE_TYPES);
                        }

                        int64_t off = (int64_t)off_v.value.intVal;
                        FILE *fd = fd_v.value.fd_val;

#ifdef WIN32
#if defined(_WIN32) && defined(_WIN32_WINNT) && (_WIN32_WINNT <= 0x0501)
                        if (xp_fseek(fd, off, SEEK_SET) != 0) {
                            ERR("seek failed", ERR_VAL_NULL);
                        }
#else
                        if (_fseeki64(fd, off, SEEK_SET) != 0) {
                            ERR("seek failed", ERR_VAL_NULL);
                        }
#endif
#else
                        if (fseeko(fd, (off_t)off, SEEK_SET) != 0) {
                            ERR("seek failed", ERR_VAL_NULL);
                        }
#endif

                        unsigned char ch;
                        if (fread(&ch, 1, 1, fd) != 1) {
                            if (feof(fd)) {
                                v.type = INT_VAL;
                                v.value.intVal = -1;
                                return v;
                            }
                            ERR("file read failed", ERR_VAL_NULL);
                        }

                        v.type = INT_VAL;
                        v.value.intVal = (int)ch;
                        return v;
                    }
                    else if (strcasecmp(name, "FWRITE") == 0) {
                        if (node->children[0]->childCount < 3) {
                            ERR("too few args", ERR_VAL_NULL);
                        }

                        Value fd_v = evalExpr(node->children[0]->children[0]);
                        Value ch_v = evalExpr(node->children[0]->children[1]);
                        Value off_v = evalExpr(node->children[0]->children[2]);

                        if (fd_v.type != FD_VAL) {
                            ERR("not a file", INCOMPATIBLE_TYPES);
                        }
                        if (fd_v.value.fd_val == NULL) {
                            return DEF_VAL;
                        }
                        if (ch_v.type != INT_VAL) {
                            ERR("byte is not an integer", INCOMPATIBLE_TYPES);
                        }
                        if (off_v.type != INT_VAL) {
                            ERR("offset is not an integer", INCOMPATIBLE_TYPES);
                        }
                        if (ch_v.value.intVal < 0 || ch_v.value.intVal > 255) {
                            ERR("byte out of range", ERR_VAL_NULL);
                        }

                        int64_t off = (int64_t)off_v.value.intVal;
                        FILE *fd = fd_v.value.fd_val;

#ifdef WIN32
#if defined(_WIN32) && defined(_WIN32_WINNT) && (_WIN32_WINNT <= 0x0501)
                        if (xp_fseek(fd, off, SEEK_SET) != 0) {
                            ERR("seek failed", ERR_VAL_NULL);
                        }
#else
                        if (_fseeki64(fd, off, SEEK_SET) != 0) {
                            ERR("seek failed", ERR_VAL_NULL);
                        }
#endif
#else
                        if (fseeko(fd, (off_t)off, SEEK_SET) != 0) {
                            ERR("seek failed", ERR_VAL_NULL);
                        }
#endif

                        unsigned char ch = (unsigned char)ch_v.value.intVal;
                        if (fwrite(&ch, 1, 1, fd) != 1) {
                            ERR("file write failed", ERR_VAL_NULL);
                        }

                        v.type = INT_VAL;
                        v.value.intVal = 1;
                        return v;
                    }
                    break;
                case 'G':
                    if (strcasecmp(name, "GETENV") == 0) {
                        if (node->children[0]->childCount < 1) {
                            ERR("too few args", ERR_VAL_NULL);
                        }
                        v.type = STRING_VAL;
                        Value name = evalExpr(node->children[0]->children[0]);
                        if (name.type == STRING_VAL) {
                            char *n = name.value.string.str;
                            v.value.string.str = getenv(n);
                            if (v.value.string.str == NULL)
                                v = DEF_VAL;
                            else
                                v.value.string.len = strlen(v.value.string.str);
                        }
                        else if (name.type == ARR_VAL) {
                            int size = name.value.arr.size;
                            char *p = malloc(size + 1);
                            for (int i = 0; i < size; i++) {
                                Value ch = name.value.arr.ptr[i];
                                if (ch.type != INT_VAL) {
                                    free(p);
                                    ERR("not a path", INCOMPATIBLE_TYPES);
                                }
                                p[i] = (char)ch.value.intVal;
                            }
                            p[size] = '\0';
                            v.value.string.str = getenv(p);
                            if (v.value.string.str == NULL)
                                v = DEF_VAL;
                            else
                                v.value.string.len = strlen(v.value.string.str);
                            free(p);
                        }
                        else {
                            ERR("expected string or array", INCOMPATIBLE_TYPES);
                        }
                        return v;
                    }
                case 'I':
                    if (strcasecmp(name, "INT") == 0) {
                        Value index_val = evalExpr(node->children[0]->children[0]);
                        v.type = INT_VAL;
                        if (index_val.type == FLOAT_VAL) {
                            v.value.intVal = (int64_t)index_val.value.floatVal;
                        }
                        else if (index_val.type == INT_VAL) {
                            v.value.intVal = index_val.value.intVal;
                        }
                        else if (index_val.type == BOOL_VAL) {
                            v.value.intVal = (int64_t)index_val.value.boolVal;
                        }
                        else {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        return v;
                    }
                    break;

                case 'K':
                    if (strcasecmp(name, "KEYMODE") == 0) {
                        if (node->children[0]->childCount < 1) {
                            ERR("too few args", ERR_VAL_NULL);
                        }

                        Value flag = evalExpr(node->children[0]->children[0]);
                        v.type = ARR_VAL;
                        if (flag.type == BOOL_VAL) {
                            key_mode = flag.value.boolVal;
                        }
                        else if (flag.type == INT_VAL) {
                            key_mode = (bool)flag.value.intVal;
                        }
                        else if (flag.type == FLOAT_VAL) {
                            key_mode = (bool)flag.value.floatVal;
                        }
                        else {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }

                        if (key_mode) {
                            enable_key_mode();
                        }
                        else {
                            restore_terminal();
                        }
                        return flag;
                    }
                    break;

                case 'L':
                    if (strcasecmp(name, "LEN") == 0) {
                        if (node->children[0]->childCount < 1) {
                            ERR("too few args", ERR_VAL_NULL);
                        }
                        Value o = evalExpr(node->children[0]->children[0]);
                        if (o.type != ARR_VAL && o.type != MEM_VAL && o.type != STRING_VAL) {
                            ERR("not an array, string or MEM_VAL", INCOMPATIBLE_TYPES);
                        }
                        v.type = INT_VAL;
                        if (o.type == ARR_VAL)
                            v.value.intVal = o.value.arr.size;
                        else if (o.type == STRING_VAL)
                            v.value.intVal = o.value.string.len;
                        else
                            v.value.intVal = o.value.memVal.size;
                        return v;
                    }
                    break;
                case 'M':
                    if (strcasecmp(name, "MWRITE") == 0) {
                        if (node->children[0]->childCount < 4) {
                            ERR("too few args", ERR_VAL_NULL);
                        }
                        Value disp = evalExpr(node->children[0]->children[1]);
                        Value val = evalExpr(node->children[0]->children[2]);
                        Value c = evalExpr(node->children[0]->children[3]);
                        // prevent use after free by freeing in previous evalExpr()s.
                        Value mem = evalExpr(node->children[0]->children[0]);
                        if (mem.type != MEM_VAL || disp.type != INT_VAL || val.type != INT_VAL || c.type != INT_VAL) {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        int64_t offset = disp.value.intVal;
                        int64_t count = c.value.intVal;
                        size_t size = mem.value.memVal.size;
                        if (offset < 0 || count < 0 ||
                            (uint64_t)offset > size ||
                            (uint64_t)count > size - (uint64_t)offset) {
                            ERR("index out of bound", ERR_VAL_NULL);
                        }
                        memset(
                            mem.value.memVal.ptr + disp.value.intVal,
                            val.value.intVal,
                            c.value.intVal
                        );
                        return DEF_VAL;
                    }
                    else if (strcasecmp(name, "MREAD") == 0) {
                        if (node->children[0]->childCount < 2) {
                            ERR("too few args", ERR_VAL_NULL);
                        }
                        Value disp = evalExpr(node->children[0]->children[1]);
                        // prevent use after free by freeing in the previous evalExpr().
                        Value mem = evalExpr(node->children[0]->children[0]);
                        if (mem.type != MEM_VAL || disp.type != INT_VAL) {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        int64_t offset = disp.value.intVal;
                        size_t size = mem.value.memVal.size;
                        if (offset < 0 || (uint64_t)offset >= size) {
                            ERR("index out of bound", ERR_VAL_NULL);
                        }
                        v.type = INT_VAL;
                        v.value.intVal = *(uint8_t *)(mem.value.memVal.ptr + offset);
                        return v;
                    }
                case 'N':
                    if (strcasecmp(name, "NEW") == 0) {
                        Value size = evalExpr(node->children[0]->children[0]);
                        v.type = ARR_VAL;

                        if (size.type != INT_VAL)
                            ERR("size has to be INT type", INCOMPATIBLE_TYPES);

                        if (size.value.intVal <= 0) {
                            ERR("array size can't be zero", ERR_VAL_NULL);
                        }

                        v.value.arr.refcnt = 1;
                        v.value.arr.ptr = (Value *)calloc(size.value.intVal, sizeof(Value));

                        if (v.value.arr.ptr == NULL)
                            ERR("out of memory", OUT_OF_MEMORY);

                        v.value.arr.size = size.value.intVal;
                        v.value.arr.is_new = true;
                        v.value.arr.reg =
                            insertArrPtr(
                                v.value.arr.ptr,
                                v.value.arr.size,
                                NULL,
                                NULL,
                                false,
                                &arrPtrList
                            ).value.pointer;

                        for (int i = 0; i < size.value.intVal; i++) {
                            v.value.arr.ptr[i].type = INT_VAL;
                        }
                        return v;
                    }
                    break;

                case 'R':
                    if (strcasecmp(name, "ROL") == 0) {
                        if (node->children[0]->childCount != 2)
                            ERR("ROL expects two arguments", ERR_VAL_NULL);

                        Value a = evalExpr(node->children[0]->children[0]);
                        ERR_RETURN_EVAL(a);
                        Value b = evalExpr(node->children[0]->children[1]);
                        ERR_RETURN_EVAL(b);

                        if (a.type != INT_VAL || b.type != INT_VAL)
                            ERR("incompatible types", INCOMPATIBLE_TYPES);

                        if (b.value.intVal < 0 || b.value.intVal >= 64)
                            ERR("rotation count out of range", INDEX_OUT_OF_RANGE);

                        uint64_t x = (uint64_t)a.value.intVal;
                        unsigned int n = (unsigned int)b.value.intVal;

                        v.type = INT_VAL;
                        v.value.intVal = bitsToInt(
                            n == 0 ? x : (x << n) | (x >> (64 - n)));
                        v.is_ref = false;
                        return v;
                    }
                    else if (strcasecmp(name, "ROR") == 0) {
                        if (node->children[0]->childCount != 2)
                            ERR("ROR expects two arguments", ERR_VAL_NULL);

                        Value a = evalExpr(node->children[0]->children[0]);
                        ERR_RETURN_EVAL(a);
                        Value b = evalExpr(node->children[0]->children[1]);
                        ERR_RETURN_EVAL(b);

                        if (a.type != INT_VAL || b.type != INT_VAL)
                            ERR("incompatible types", INCOMPATIBLE_TYPES);

                        if (b.value.intVal < 0 || b.value.intVal >= 64)
                            ERR("rotation count out of range", INDEX_OUT_OF_RANGE);

                        uint64_t x = (uint64_t)a.value.intVal;
                        unsigned int n = (unsigned int)b.value.intVal;

                        v.type = INT_VAL;
                        v.value.intVal = bitsToInt(
                            n == 0 ? x : (x >> n) | (x << (64 - n)));
                        v.is_ref = false;
                        return v;
                    }
                    break;

                case 'S':
                    if (strcasecmp(name, "SIN") == 0) {
                        Value index_val = evalExpr(node->children[0]->children[0]);
                        v.type = FLOAT_VAL;
                        if (index_val.type == FLOAT_VAL) {
                            v.value.floatVal = sin(index_val.value.floatVal);
                        }
                        else if (index_val.type == INT_VAL) {
                            v.value.floatVal = sin(index_val.value.intVal);
                        }
                        else {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        return v;
                    }
                    else if (strcasecmp(name, "SINF") == 0) {
                        Value index_val = evalExpr(node->children[0]->children[0]);
                        v.type = FLOAT_VAL;
                        if (index_val.type == FLOAT_VAL) {
                            v.value.floatVal = sinf(index_val.value.floatVal);
                        }
                        else if (index_val.type == INT_VAL) {
                            v.value.floatVal = sinf(index_val.value.intVal);
                        }
                        else {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        return v;
                    }
                    else if (strcasecmp(name, "SHL") == 0) {
                        if (node->children[0]->childCount != 2)
                            ERR("SHL expects two arguments", ERR_VAL_NULL);

                        Value a = evalExpr(node->children[0]->children[0]);
                        ERR_RETURN_EVAL(a);
                        Value b = evalExpr(node->children[0]->children[1]);
                        ERR_RETURN_EVAL(b);

                        if (a.type != INT_VAL || b.type != INT_VAL)
                            ERR("incompatible types", INCOMPATIBLE_TYPES);

                        if (b.value.intVal < 0 || b.value.intVal >= 64)
                            ERR("shift count out of range", INDEX_OUT_OF_RANGE);

                        v.type = INT_VAL;
                        v.value.intVal = bitsToInt(
                            (uint64_t)a.value.intVal << b.value.intVal);
                        v.is_ref = false;
                        return v;
                    }
                    else if (strcasecmp(name, "SHR") == 0) {
                        if (node->children[0]->childCount != 2)
                            ERR("SHR expects two arguments", ERR_VAL_NULL);

                        Value a = evalExpr(node->children[0]->children[0]);
                        ERR_RETURN_EVAL(a);
                        Value b = evalExpr(node->children[0]->children[1]);
                        ERR_RETURN_EVAL(b);

                        if (a.type != INT_VAL || b.type != INT_VAL)
                            ERR("incompatible types", INCOMPATIBLE_TYPES);

                        if (b.value.intVal < 0 || b.value.intVal >= 64)
                            ERR("shift count out of range", INDEX_OUT_OF_RANGE);

                        uint64_t x = (uint64_t)a.value.intVal;
                        unsigned int n = (unsigned int)b.value.intVal;
                        uint64_t r = x >> n;

                        if (n != 0 && (x >> 63))
                            r |= UINT64_MAX << (64 - n);

                        v.type = INT_VAL;
                        v.value.intVal = bitsToInt(r);
                        v.is_ref = false;
                        return v;
                    }
#ifdef __linux
                    else if (strcasecmp(name, "SYSCALL") == 0) {
                        if (node->children[0]->childCount < 1) {
                            ERR("too few args", ERR_VAL_NULL);
                        }
                        Value n = evalExpr(node->children[0]->children[0]);
                        ERR_RETURN_EVAL(n);
                        if (n.type != INT_VAL || n.value.intVal < 0) {
                            ERR("SYSCALL expect a positive integer as syscall number", INCOMPATIBLE_TYPES);
                        }
                        long num = (long)n.value.intVal;
                        unsigned int arg_count = node->children[0]->childCount - 1;
                        long args[6];
                        if (arg_count > 6) {
                            arg_count = 6;
                        }
                        for (unsigned int i = 0; i < arg_count; i++) {
                            Value arg = evalExpr(node->children[0]->children[i + 1]);
                            ERR_RETURN_EVAL(arg);
                            switch (arg.type) {
                                case INT_VAL:
                                    args[i] = (long)arg.value.intVal;
                                    break;
                                case BOOL_VAL:
                                    args[i] = (long)arg.value.boolVal;
                                    break;
                                case MEM_VAL:
                                    args[i] = (long)(uintptr_t)arg.value.memVal.ptr;
                                    break;
                                default:
                                    ERR("SYSCALL expects INT, BOOL or MEM_VAL as args", INCOMPATIBLE_TYPES);
                            }
                        }

                        v = DEF_VAL;
                        switch (arg_count) {
                            case 0:
                                v.value.intVal = syscall(num);
                                break;
                            case 1:
                                v.value.intVal = syscall(num, args[0]);
                                break;
                            case 2:
                                v.value.intVal = syscall(num, args[0], args[1]);
                                break;
                            case 3:
                                v.value.intVal = syscall(num, args[0], args[1], args[2]);
                                break;
                            case 4:
                                v.value.intVal = syscall(num, args[0], args[1], args[2], args[3]);
                                break;
                            case 5:
                                v.value.intVal = syscall(num, args[0], args[1], args[2], args[3], args[4]);
                                break;
                            case 6:
                                v.value.intVal = syscall(num, args[0], args[1], args[2],
                                                        args[3], args[4], args[5]);
                                break;
                        }
                        return v;
                    }
#endif
                    break;
                case 'T':
                    if (strcasecmp(name, "TAN") == 0) {
                        Value index_val = evalExpr(node->children[0]->children[0]);
                        v.type = FLOAT_VAL;
                        if (index_val.type == FLOAT_VAL) {
                            v.value.floatVal = tan(index_val.value.floatVal);
                        }
                        else if (index_val.type == INT_VAL) {
                            v.value.floatVal = tan(index_val.value.intVal);
                        }
                        else {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        return v;
                    }
                    else if (strcasecmp(name, "TANF") == 0) {
                        Value index_val = evalExpr(node->children[0]->children[0]);
                        v.type = FLOAT_VAL;
                        if (index_val.type == FLOAT_VAL) {
                            v.value.floatVal = tanf(index_val.value.floatVal);
                        }
                        else if (index_val.type == INT_VAL) {
                            v.value.floatVal = tanf(index_val.value.intVal);
                        }
                        else {
                            ERR("incompatible types", INCOMPATIBLE_TYPES);
                        }
                        return v;
                    }
                    break;

                case 'U':
                    if (strcasecmp(name, "USHR") == 0) {
                        if (node->children[0]->childCount != 2)
                            ERR("USHR expects two arguments", ERR_VAL_NULL);

                        Value a = evalExpr(node->children[0]->children[0]);
                        ERR_RETURN_EVAL(a);
                        Value b = evalExpr(node->children[0]->children[1]);
                        ERR_RETURN_EVAL(b);

                        if (a.type != INT_VAL || b.type != INT_VAL)
                            ERR("incompatible types", INCOMPATIBLE_TYPES);

                        if (b.value.intVal < 0 || b.value.intVal >= 64)
                            ERR("shift count out of range", INDEX_OUT_OF_RANGE);

                        v.type = INT_VAL;
                        v.value.intVal = bitsToInt(
                            (uint64_t)a.value.intVal >> b.value.intVal);
                        v.is_ref = false;
                        return v;
                    }
                    break;
            }
            ERR("variable not found", VAR_NOT_FOUND);
skip_builtin2:
            if (id.type != ARR_VAL && id.type != STRING_VAL && id.type != FUN_VAL)
                ERR("not an array or a function", INCOMPATIBLE_TYPES);
            int i = 0;
            int cnt = node->children[0]->childCount;
            if (id.type == ARR_VAL) {
next_arr_index:
                ;
                Value index_val = evalExpr(node->children[0]->children[i]);
                ERR_RETURN_EVAL(index_val);
                if (index_val.type != INT_VAL)
                    ERR("index has to be INT type", INCOMPATIBLE_TYPES);
                int index = index_val.value.intVal;
                if (index >= id.value.arr.size || index < 0)
                    ERR("index out of range", INDEX_OUT_OF_RANGE);
                Value *base = id.value.arr.ptr;
                Value *ptr = base + index;
                v.type = ptr->type;
                v.value = ptr->value;
                if (v.type == ARR_VAL) {
                    v.value.arr.is_new = false;
                }
                if (IS_ERR(v))
                    ERR("uninitialized value", UNINIT_VAL);
                if (i < cnt - 1) {
                    if (v.type != ARR_VAL)
                        ERR("not an array", INCOMPATIBLE_TYPES);
                    id = v;
                    i++;
                    goto next_arr_index;
                }
            }
            else if (id.type == STRING_VAL) {
                if (cnt > 1)
                    ERR("index out of range", INDEX_OUT_OF_RANGE);
                Value index_val = evalExpr(node->children[0]->children[i]);
                ERR_RETURN_EVAL(index_val);
                if (index_val.type != INT_VAL)
                    ERR("index has to be INT type", INCOMPATIBLE_TYPES);
                int index = index_val.value.intVal;
                if (index >= id.value.string.len || index < 0)
                    ERR("index out of range", INDEX_OUT_OF_RANGE);
                char *base = id.value.string.str;
                char *ptr = base + index;
                v.type = INT_VAL;
                v.value.intVal = *ptr;
                if (IS_ERR(v))
                    ERR("uninitialized value", UNINIT_VAL);
            }
            else if (id.type == FUN_VAL) {
                int cnt = node->children[0]->childCount;
                Value *param = malloc(cnt * sizeof (Value));
                ArrPtrList **paramReg = malloc(cnt * sizeof (ArrPtrList *));
                bool is_new = false;
                for (int i = 0; i < cnt; i++) {
                    arg_depth++;
                    param[i] = evalExpr(node->children[0]->children[i]);
                    arg_depth--;
                    if (param[i].type == MEM_VAL) {
                        ERR("can't pass MEM_VAR to an user defined function.", INCOMPATIBLE_TYPES);
                    }
                    if (param[i].type == ARR_VAL) {
                        // insert iff it's new
                        if (! is_new && param[i].value.arr.is_new) {
                            is_new = true;
                        }
                        paramReg[i] = 
                            insertArrPtr(
                                param[i].value.arr.ptr,
                                param[i].value.arr.size,
                                param[i].value.arr.reg,
                                &param[i],
                                false,
                                &tmp_arr
                            ).value.pointer;
                    }
                    if (IS_ERR(param[i])) {
                        Value ret = param[i];
                        bool need_gc = tmp_arr.next && is_new;
                        if (need_gc) {
                            mark_reachable(NULL, arg_depth > 0);
                            mark_stale(NULL, arg_depth > 0);
                        }
                        ArrPtrList *cur = tmp_arr.next;
                        ArrPtrList *prev = &tmp_arr;
                        while (cur != NULL && is_new) {
                            ArrPtrList *next = cur->next;
                            ArrPtrList *ptr = cur->reg;
                            if (!ptr->isReachable) {
                                prev->next = next;
                                if (cur->param)
                                    *cur->param = DEF_VAL;
                                free(cur);
                            } else {
                                //mark_reachable_deep(cur->reg, cur->size, NULL);
                                prev = cur;
                            }
                            cur = next;
                        }
                        if (need_gc){
                            gc();
                            del_freed_arr_pointer_in_var();
                        }
                        for (int j = 0; j < i; j++) {
                            if (param[j].type == ARR_VAL) {
                                paramReg[j]->param = NULL;
                            }
                        }
                        free(param);
                        free(paramReg);
                        return ret;
                    }
                }
                Value ret = call(&id, param, cnt);
                bool need_gc = tmp_arr.next && is_new;
                if (need_gc)
                    mark_reachable(NULL, arg_depth > 0);
                if (ret.type == ARR_VAL)
                    mark_reachable_deep(ret.value.arr.reg, ret.value.arr.size, NULL);
                if (need_gc)
                    mark_stale(NULL, arg_depth > 0);
                if (ret.type == ARR_VAL)
                    mark_stale_deep(&ret, NULL);
                ArrPtrList *cur = tmp_arr.next;
                ArrPtrList *prev = &tmp_arr;
                while (cur != NULL && is_new) {
                    ArrPtrList *next = cur->next;
                    ArrPtrList *ptr = cur->reg;
                    if (!ptr->isReachable) {
                        prev->next = next;
                        if (cur->param)
                            *cur->param = DEF_VAL;
                        free(cur);
                    } else {
                        //mark_reachable_deep(cur->reg, cur->size, NULL);
                        prev = cur;
                    }
                    cur = next;
                }
                if (need_gc) {
                    gc();
                    del_freed_arr_pointer_in_var();
                }
                for (int i = 0; i < cnt; i++) {
                    if (param[i].type == ARR_VAL) {
                        paramReg[i]->param = NULL;
                    }
                }
                free(param);
                free(paramReg);
                return ret;
            }
        }
    }
    return v;
}
