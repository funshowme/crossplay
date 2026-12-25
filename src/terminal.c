#include "terminal.h"

void terminal_print(int stream, const char *format, ...)
{
    va_list arguments;
    Buffer text = {0};
    va_start(arguments, format);
    buffer_arguments(&text, format, arguments);
    va_end(arguments);
    terminal_write(stream, buffer_string(&text), text.size);
    buffer_free(&text);
}
