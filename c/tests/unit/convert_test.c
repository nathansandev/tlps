#include "internal/convert.h"

#include "tlps/allocator.h"
#include "tlps/document.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expression) \
    do                    \
    {                     \
        if (!(expression)) \
        {                 \
            return 1;     \
        }                 \
    } while (0)

typedef struct TestNode
{
    char kind;
    char *text;
    struct TestNode *parent;
    size_t parent_index;
    struct TestNode **children;
    size_t child_count;
    size_t child_capacity;
    int committed;
    int aborted;
} TestNode;

typedef struct TestState
{
    int reject_on_number;
    int fail_alloc_after;
    int alloc_count;
    size_t aborted;
    size_t committed;
    TestNode *pending_parent;
    size_t pending_index;
    int pending_child;
    int return_child_handles;
    int saw_defaulted;
    int saw_enum;
    int saw_union;
    int saw_alias;
    int saw_null;
} TestState;

static char *copy_text(const char *text)
{
    size_t length = strlen(text);
    char *copy = (char *)malloc(length + 1u);

    if (copy == NULL)
    {
        return NULL;
    }
    memcpy(copy, text, length + 1u);
    return copy;
}

static TestNode *node_new(TestState *state, char kind)
{
    TestNode *node;

    ++state->alloc_count;
    if (state->fail_alloc_after >= 0 &&
        state->alloc_count > state->fail_alloc_after)
    {
        return NULL;
    }
    node = (TestNode *)calloc(1u, sizeof(*node));
    if (node == NULL)
    {
        return NULL;
    }
    node->kind = kind;
    return node;
}

static void node_free(TestNode *node)
{
    if (node == NULL)
    {
        return;
    }
    free(node->text);
    for (size_t index = 0u; index < node->child_count; ++index)
    {
        node_free(node->children[index]);
    }
    free(node->children);
    free(node);
}

static Tlps_Status cb_begin(void *user_data,
                            const Tlps_Value *value,
                            const Tlps_ValueInfo *info,
                            void **out_node)
{
    TestState *state = (TestState *)user_data;
    TestNode *node;
    char kind = '?';

    (void)value;
    if (info->category == TLPS_VALUE_NULL)
    {
        kind = 'N';
    }
    else if (info->category == TLPS_VALUE_BOOL)
    {
        kind = 'B';
    }
    else if (info->category == TLPS_VALUE_STRING)
    {
        kind = 'S';
    }
    else if (info->category == TLPS_VALUE_NUMBER)
    {
        kind = '#';
    }
    else if (info->category == TLPS_VALUE_ARRAY)
    {
        kind = 'A';
    }
    else if (info->category == TLPS_VALUE_OBJECT)
    {
        kind = 'O';
    }
    if ((info->flags & TLPS_VALUE_FLAG_DEFAULTED) != 0u)
    {
        state->saw_defaulted = 1;
    }
    if ((info->flags & TLPS_VALUE_FLAG_ENUM) != 0u)
    {
        state->saw_enum = 1;
    }
    if ((info->flags & TLPS_VALUE_FLAG_UNION) != 0u)
    {
        state->saw_union = 1;
    }
    if ((info->flags & TLPS_VALUE_FLAG_ALIAS) != 0u)
    {
        state->saw_alias = 1;
    }
    if (info->category == TLPS_VALUE_NULL)
    {
        state->saw_null = 1;
    }
    node = node_new(state, kind);
    if (node == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    if (state->pending_child != 0)
    {
        node->parent = state->pending_parent;
        node->parent_index = state->pending_index;
        state->pending_parent->children[state->pending_index] = node;
        if (state->pending_parent->child_count <= state->pending_index)
        {
            state->pending_parent->child_count = state->pending_index + 1u;
        }
        state->pending_parent = NULL;
        state->pending_index = 0u;
        state->pending_child = 0;
    }
    *out_node = node;
    return TLPS_STATUS_OK;
}

static Tlps_Status cb_assign_null(void *user_data, void *node)
{
    TestNode *typed = (TestNode *)node;
    (void)user_data;
    typed->text = copy_text("null");
    return typed->text == NULL ? TLPS_STATUS_OUT_OF_MEMORY : TLPS_STATUS_OK;
}

static Tlps_Status cb_assign_bool(void *user_data, void *node, Tlps_Bool value)
{
    TestNode *typed = (TestNode *)node;
    (void)user_data;
    typed->text = copy_text(value == TLPS_TRUE ? "true" : "false");
    return typed->text == NULL ? TLPS_STATUS_OUT_OF_MEMORY : TLPS_STATUS_OK;
}

static Tlps_Status cb_assign_string(void *user_data,
                                    void *node,
                                    Tlps_TextView text)
{
    TestNode *typed = (TestNode *)node;
    (void)user_data;
    typed->text = (char *)malloc(text.length + 1u);
    if (typed->text == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    if (text.length != 0u)
    {
        memcpy(typed->text, text.data, text.length);
    }
    typed->text[text.length] = '\0';
    return TLPS_STATUS_OK;
}

static Tlps_Status cb_assign_number(void *user_data,
                                    void *node,
                                    Tlps_TextView lexeme)
{
    TestState *state = (TestState *)user_data;
    TestNode *typed = (TestNode *)node;

    if (state->reject_on_number)
    {
        return TLPS_STATUS_CALLBACK_ERROR;
    }
    typed->text = (char *)malloc(lexeme.length + 1u);
    if (typed->text == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    if (lexeme.length != 0u)
    {
        memcpy(typed->text, lexeme.data, lexeme.length);
    }
    typed->text[lexeme.length] = '\0';
    return TLPS_STATUS_OK;
}

static Tlps_Status cb_begin_array(void *user_data, void *node, size_t length)
{
    TestNode *typed = (TestNode *)node;
    (void)user_data;
    typed->child_capacity = length;
    if (length != 0u)
    {
        typed->children =
            (TestNode **)calloc(length, sizeof(*typed->children));
        if (typed->children == NULL)
        {
            return TLPS_STATUS_OUT_OF_MEMORY;
        }
    }
    return TLPS_STATUS_OK;
}

static Tlps_Status cb_begin_object(void *user_data, void *node, size_t count)
{
    return cb_begin_array(user_data, node, count);
}

static Tlps_Status cb_enter_index(void *user_data,
                                  void *parent,
                                  size_t index,
                                  void **out_child)
{
    TestState *state = (TestState *)user_data;
    TestNode *typed = (TestNode *)parent;

    if (typed == NULL || index >= typed->child_capacity)
    {
        return TLPS_STATUS_CALLBACK_ERROR;
    }
    if (state->return_child_handles != 0)
    {
        TestNode *child = node_new(state, '?');
        if (child == NULL)
        {
            return TLPS_STATUS_OUT_OF_MEMORY;
        }
        child->parent = typed;
        child->parent_index = index;
        typed->children[index] = child;
        if (typed->child_count <= index)
        {
            typed->child_count = index + 1u;
        }
        *out_child = child;
        return TLPS_STATUS_OK;
    }
    state->pending_parent = typed;
    state->pending_index = index;
    state->pending_child = 1;
    *out_child = NULL;
    return TLPS_STATUS_OK;
}

static Tlps_Status cb_enter_key(void *user_data,
                                void *parent,
                                Tlps_TextView key,
                                void **out_child)
{
    TestState *state = (TestState *)user_data;
    TestNode *typed = (TestNode *)parent;
    (void)key;
    if (typed == NULL || typed->child_count >= typed->child_capacity)
    {
        return TLPS_STATUS_CALLBACK_ERROR;
    }
    if (state->return_child_handles != 0)
    {
        TestNode *child = node_new(state, '?');
        if (child == NULL)
        {
            return TLPS_STATUS_OUT_OF_MEMORY;
        }
        child->parent = typed;
        child->parent_index = typed->child_count;
        typed->children[typed->child_count] = child;
        ++typed->child_count;
        *out_child = child;
        return TLPS_STATUS_OK;
    }
    state->pending_parent = typed;
    state->pending_index = typed->child_count;
    state->pending_child = 1;
    *out_child = NULL;
    return TLPS_STATUS_OK;
}

static Tlps_Status cb_commit(void *user_data, void *node)
{
    TestState *state = (TestState *)user_data;
    TestNode *typed = (TestNode *)node;
    typed->committed = 1;
    ++state->committed;
    return TLPS_STATUS_OK;
}

static void cb_abort(void *user_data, void *node)
{
    TestState *state = (TestState *)user_data;
    TestNode *typed = (TestNode *)node;

    if (typed->parent != NULL &&
        typed->parent->children[typed->parent_index] == typed)
    {
        typed->parent->children[typed->parent_index] = NULL;
    }
    if (state->pending_parent == typed)
    {
        state->pending_parent = NULL;
        state->pending_index = 0u;
        state->pending_child = 0;
    }
    typed->aborted = 1;
    ++state->aborted;
    node_free(typed);
}

static void fill_callbacks(Tlps_ConvertCallbacks *callbacks, TestState *state)
{
    memset(callbacks, 0, sizeof(*callbacks));
    callbacks->struct_size = (uint32_t)sizeof(*callbacks);
    callbacks->user_data = state;
    callbacks->begin = cb_begin;
    callbacks->assign_null = cb_assign_null;
    callbacks->assign_bool = cb_assign_bool;
    callbacks->assign_string = cb_assign_string;
    callbacks->assign_number = cb_assign_number;
    callbacks->begin_array = cb_begin_array;
    callbacks->begin_object = cb_begin_object;
    callbacks->enter_index = cb_enter_index;
    callbacks->enter_key = cb_enter_key;
    callbacks->commit = cb_commit;
    callbacks->abort = cb_abort;
}

static int test_scalar_and_container(void)
{
    Tlps_Allocator allocator;
    Tlps_ContextOptions options;
    Tlps_ParseOptions parse_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    const Tlps_Value *value = NULL;
    Tlps_ConvertCallbacks callbacks;
    TestState state = {0};
    void *root = NULL;
    TestNode *node;
    const char *source =
        "const n = 42;\n"
        "const s = \"hi\";\n"
        "const a = [1, true, null];\n"
        "const o = {x: 1, y: \"z\"};\n";

    state.fail_alloc_after = -1;

    CHECK(Tlps_Allocator_Init(&allocator) == TLPS_STATUS_OK);
    CHECK(Tlps_ContextOptions_Init(&options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    options.allocator = &allocator;
    CHECK(Tlps_Context_Create(&options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_ParseMemory(
              context,
              (Tlps_ByteView){(const uint8_t *)source, strlen(source)},
              &parse_options,
              &document,
              NULL) == TLPS_STATUS_OK);
    fill_callbacks(&callbacks, &state);
    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"n", 1u},
                              &value) == TLPS_STATUS_OK);
    CHECK(Tlps_Convert_Value(value, &callbacks, NULL, &root) == TLPS_STATUS_OK);
    node = (TestNode *)root;
    CHECK(node != NULL && node->kind == '#' && strcmp(node->text, "42") == 0);
    CHECK(node->committed == 1);
    node_free(node);
    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"a", 1u},
                              &value) == TLPS_STATUS_OK);
    root = NULL;
    CHECK(Tlps_Convert_Value(value, &callbacks, NULL, &root) == TLPS_STATUS_OK);
    node = (TestNode *)root;
    CHECK(node != NULL && node->kind == 'A' && node->committed == 1);
    node_free(node);
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    return 0;
}

static int test_abort_on_rejection(void)
{
    Tlps_Allocator allocator;
    Tlps_ContextOptions options;
    Tlps_ParseOptions parse_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    const Tlps_Value *value = NULL;
    Tlps_ConvertCallbacks callbacks;
    TestState state = {0};
    void *root = NULL;
    const char *source = "const a = [1, 2];\n";

    state.reject_on_number = 1;
    state.fail_alloc_after = -1;

    CHECK(Tlps_Allocator_Init(&allocator) == TLPS_STATUS_OK);
    CHECK(Tlps_ContextOptions_Init(&options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    options.allocator = &allocator;
    CHECK(Tlps_Context_Create(&options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_ParseMemory(
              context,
              (Tlps_ByteView){(const uint8_t *)source, strlen(source)},
              &parse_options,
              &document,
              NULL) == TLPS_STATUS_OK);
    fill_callbacks(&callbacks, &state);
    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"a", 1u},
                              &value) == TLPS_STATUS_OK);
    CHECK(Tlps_Convert_Value(value, &callbacks, NULL, &root) ==
          TLPS_STATUS_CALLBACK_ERROR);
    CHECK(root == NULL);
    CHECK(state.aborted >= 1u);
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    return 0;
}

static int test_returned_child_handles(void)
{
    Tlps_Allocator allocator;
    Tlps_ContextOptions options;
    Tlps_ParseOptions parse_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    const Tlps_Value *value = NULL;
    Tlps_ConvertCallbacks callbacks;
    TestState state = {0};
    void *root = NULL;
    TestNode *node;
    const char *source = "const a = [1, true];\nconst o = {x: 2};\n";

    state.fail_alloc_after = -1;
    state.return_child_handles = 1;
    CHECK(Tlps_Allocator_Init(&allocator) == TLPS_STATUS_OK);
    CHECK(Tlps_ContextOptions_Init(&options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    options.allocator = &allocator;
    CHECK(Tlps_Context_Create(&options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_ParseMemory(
              context,
              (Tlps_ByteView){(const uint8_t *)source, strlen(source)},
              &parse_options,
              &document,
              NULL) == TLPS_STATUS_OK);
    fill_callbacks(&callbacks, &state);
    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"a", 1u},
                              &value) == TLPS_STATUS_OK);
    CHECK(Tlps_Convert_Value(value, &callbacks, NULL, &root) == TLPS_STATUS_OK);
    node = (TestNode *)root;
    CHECK(node != NULL && node->child_count == 2u);
    CHECK(node->children[0] != NULL && strcmp(node->children[0]->text, "1") == 0);
    CHECK(node->children[1] != NULL && strcmp(node->children[1]->text, "true") == 0);
    node_free(node);
    root = NULL;
    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"o", 1u},
                              &value) == TLPS_STATUS_OK);
    CHECK(Tlps_Convert_Value(value, &callbacks, NULL, &root) == TLPS_STATUS_OK);
    node = (TestNode *)root;
    CHECK(node != NULL && node->child_count == 1u);
    CHECK(node->children[0] != NULL && strcmp(node->children[0]->text, "2") == 0);
    node_free(node);
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    return 0;
}

static int test_alloc_failure_cleanup(void)
{
    Tlps_Allocator allocator;
    Tlps_ContextOptions options;
    Tlps_ParseOptions parse_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    const Tlps_Value *value = NULL;
    Tlps_ConvertCallbacks callbacks;
    TestState state = {0};
    void *root = NULL;
    const char *source = "const o = {a: 1, b: 2};\n";

    state.fail_alloc_after = 1;

    CHECK(Tlps_Allocator_Init(&allocator) == TLPS_STATUS_OK);
    CHECK(Tlps_ContextOptions_Init(&options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    options.allocator = &allocator;
    CHECK(Tlps_Context_Create(&options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_ParseMemory(
              context,
              (Tlps_ByteView){(const uint8_t *)source, strlen(source)},
              &parse_options,
              &document,
              NULL) == TLPS_STATUS_OK);
    fill_callbacks(&callbacks, &state);
    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"o", 1u},
                              &value) == TLPS_STATUS_OK);
    CHECK(Tlps_Convert_Value(value, &callbacks, NULL, &root) ==
          TLPS_STATUS_OUT_OF_MEMORY);
    CHECK(root == NULL);
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    return 0;
}

static int test_typed_metadata_and_nested_values(void)
{
    Tlps_Allocator allocator;
    Tlps_ContextOptions options;
    Tlps_ParseOptions parse_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    const Tlps_Value *value = NULL;
    Tlps_ConvertCallbacks callbacks;
    TestState state = {0};
    void *root = NULL;
    TestNode *node;
    const char *source =
        "type Port = uint16;\n"
        "enum Mode: string { dev = \"dev\"; prod = \"prod\"; }\n"
        "struct Config { port: Port = 80; note: optional<string> }\n"
        "type Strings = map<string>;\n"
        "type Numbers = map<number>;\n"
        "type Choice = Strings | Numbers;\n"
        "type Nullable = string | null;\n"
        "type Pair = tuple<number, string>;\n"
        "const config = Config{note = \"ok\"};\n"
        "const mode: Mode = \"dev\";\n"
        "const nullable: Nullable = null;\n"
        "const pair: Pair = [1, \"x\"];\n"
        "const choice: Choice = {\"$type\": \"Strings\", name: \"edge\"};\n"
        "const alias = config;\n";

    state.fail_alloc_after = -1;
    CHECK(Tlps_Allocator_Init(&allocator) == TLPS_STATUS_OK);
    CHECK(Tlps_ContextOptions_Init(&options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    options.allocator = &allocator;
    CHECK(Tlps_Context_Create(&options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_ParseMemory(
              context,
              (Tlps_ByteView){(const uint8_t *)source, strlen(source)},
              &parse_options,
              &document,
              NULL) == TLPS_STATUS_OK);
    fill_callbacks(&callbacks, &state);

    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"config", 6u},
                              &value) == TLPS_STATUS_OK);
    CHECK(Tlps_Convert_Value(value, &callbacks, NULL, &root) == TLPS_STATUS_OK);
    node = (TestNode *)root;
    CHECK(node != NULL && node->kind == 'O' && node->child_count == 2u);
    CHECK(node->children[0] != NULL && strcmp(node->children[0]->text, "80") == 0);
    CHECK(state.saw_defaulted != 0);
    node_free(node);

    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"mode", 4u},
                              &value) == TLPS_STATUS_OK);
    root = NULL;
    CHECK(Tlps_Convert_Value(value, &callbacks, NULL, &root) == TLPS_STATUS_OK);
    CHECK(state.saw_enum != 0);
    node_free((TestNode *)root);

    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"nullable", 8u},
                              &value) == TLPS_STATUS_OK);
    root = NULL;
    CHECK(Tlps_Convert_Value(value, &callbacks, NULL, &root) == TLPS_STATUS_OK);
    CHECK(state.saw_null != 0);
    node_free((TestNode *)root);

    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"pair", 4u},
                              &value) == TLPS_STATUS_OK);
    root = NULL;
    CHECK(Tlps_Convert_Value(value, &callbacks, NULL, &root) == TLPS_STATUS_OK);
    node = (TestNode *)root;
    CHECK(node != NULL && node->kind == 'A' && node->child_count == 2u);
    node_free(node);

    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"choice", 6u},
                              &value) == TLPS_STATUS_OK);
    root = NULL;
    CHECK(Tlps_Convert_Value(value, &callbacks, NULL, &root) == TLPS_STATUS_OK);
    CHECK(state.saw_union != 0);
    node_free((TestNode *)root);

    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"alias", 5u},
                              &value) == TLPS_STATUS_OK);
    root = NULL;
    CHECK(Tlps_Convert_Value(value, &callbacks, NULL, &root) == TLPS_STATUS_OK);
    CHECK(state.saw_alias != 0);
    node_free((TestNode *)root);

    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    return 0;
}

int main(void)
{
    CHECK(test_scalar_and_container() == 0);
    CHECK(test_abort_on_rejection() == 0);
    CHECK(test_returned_child_handles() == 0);
    CHECK(test_alloc_failure_cleanup() == 0);
    CHECK(test_typed_metadata_and_nested_values() == 0);
    return 0;
}
