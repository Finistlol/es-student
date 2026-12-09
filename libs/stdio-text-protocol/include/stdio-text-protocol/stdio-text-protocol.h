#pragma once

#include <stdbool.h>
#include <stdint.h>

#define STDIO_TEXT_PROTOCOL_LINE_SIZE 64
#define STDIO_TEXT_PROTOCOL_MAX_ARGS 4
#define STDIO_TEXT_PROTOCOL_QUOTED_LINE_SIZE 128
#define STDIO_TEXT_PROTOCOL_QUOTED_MAX_ARGS 8

// команда, принятая из одной строки
typedef struct
{
    const char *name;
    uint32_t argc;
    const char *argv[STDIO_TEXT_PROTOCOL_QUOTED_MAX_ARGS];

    // Строка длиннее буфера или обычный приём отбросил лишние аргументы.
    bool truncated;

    // Остаток строки после четвёртого аргумента в режиме handle_with_tail.
    const char *tail;
} command_t;

void stdio_text_protocol_init(void);

// Читает один символ, не ожидая его. Когда строка закончена, возвращает
// команду, иначе NULL. Команда действительна до следующего вызова.
const command_t *stdio_text_protocol_handle(void);

// Принимает четыре отдельных аргумента и оставляет всё после следующего
// разделителя в tail, включая пробелы. Без разделителя tail равен NULL.
const command_t *stdio_text_protocol_handle_with_tail(void);

const command_t *stdio_text_protocol_handle_quoted(bool *invalid_quotes);

// Возвращает исходную строку без перевода строки. Действительна до
// следующего чтения. Используйте один способ приёма за раз.
const char *stdio_text_protocol_handle_line(bool *truncated);
