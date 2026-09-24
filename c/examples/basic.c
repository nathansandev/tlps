#include "tlps/allocator.h"
#include "tlps/document.h"
#include "tlps/encode.h"
#include "tlps/value.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void print_text(const char *label, Tlps_TextView text)
{
    fputs(label, stdout);
    if (text.length != 0u)
    {
        (void)fwrite(text.data, 1u, text.length, stdout);
    }
    fputc('\n', stdout);
}

int main(void)
{
    const char source[] =
        "const host = \"localhost\";\n"
        "const port = 8080;\n"
        "default host;\n";
    Tlps_Allocator allocator;
    Tlps_ContextOptions context_options;
    Tlps_ParseOptions parse_options;
    Tlps_EncodeOptions encode_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    Tlps_EncodedBuffer *encoded = NULL;
    const Tlps_Value *host = NULL;
    const Tlps_Value *port = NULL;
    const Tlps_Value *default_value = NULL;
    Tlps_TextView text = {0};
    Tlps_ByteView encoded_view = {0};
    int result = 1;

    if (Tlps_Allocator_Init(&allocator) != TLPS_STATUS_OK ||
        Tlps_ContextOptions_Init(&context_options) != TLPS_STATUS_OK ||
        Tlps_ParseOptions_Init(&parse_options) != TLPS_STATUS_OK ||
        Tlps_EncodeOptions_Init(&encode_options) != TLPS_STATUS_OK)
    {
        goto cleanup;
    }
    context_options.allocator = &allocator;
    if (Tlps_Context_Create(&context_options, &context) != TLPS_STATUS_OK ||
        Tlps_Document_ParseMemory(
            context,
            (Tlps_ByteView){(const uint8_t *)source, strlen(source)},
            &parse_options,
            &document,
            NULL) != TLPS_STATUS_OK)
    {
        goto cleanup;
    }
    if (Tlps_Document_Value(document,
                            (Tlps_TextView){"host", 4u},
                            &host) != TLPS_STATUS_OK ||
        Tlps_Document_Value(document,
                            (Tlps_TextView){"port", 4u},
                            &port) != TLPS_STATUS_OK ||
        Tlps_Document_Default(document, &default_value) != TLPS_STATUS_OK ||
        Tlps_Value_GetString(host, &text) != TLPS_STATUS_OK)
    {
        goto cleanup;
    }
    print_text("host=", text);
    if (Tlps_Value_GetNumber(port, &text) != TLPS_STATUS_OK)
    {
        goto cleanup;
    }
    print_text("port=", text);
    if (Tlps_Value_GetString(default_value, &text) != TLPS_STATUS_OK)
    {
        goto cleanup;
    }
    print_text("default=", text);
    if (Tlps_Document_EncodeOwned(document, &encode_options, &encoded) !=
            TLPS_STATUS_OK ||
        Tlps_EncodedBuffer_Data(encoded, &encoded_view) != TLPS_STATUS_OK)
    {
        goto cleanup;
    }
    fputs("canonical:\n", stdout);
    if (encoded_view.length != 0u)
    {
        (void)fwrite(encoded_view.data, 1u, encoded_view.length, stdout);
    }
    result = 0;

cleanup:
    if (encoded != NULL)
    {
        (void)Tlps_EncodedBuffer_Release(encoded);
    }
    if (document != NULL)
    {
        (void)Tlps_Document_Release(document);
    }
    if (context != NULL)
    {
        (void)Tlps_Context_Release(context);
    }
    return result;
}
