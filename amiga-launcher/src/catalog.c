#include "catalog.h"

#include <ctype.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    FILE *input;
    char *error;
    size_t error_size;
} JsonParser;

static void set_error(char *error, size_t error_size, const char *message)
{
    if (error && error_size) {
        strncpy(error, message, error_size - 1);
        error[error_size - 1] = '\0';
    }
}

static int parser_error(JsonParser *parser, const char *message)
{
    set_error(parser->error, parser->error_size, message);
    return 0;
}

static int skip_space(JsonParser *parser)
{
    int c;
    do {
        c = fgetc(parser->input);
    } while (c != EOF && isspace((unsigned char)c));

    if (c != EOF && ungetc(c, parser->input) == EOF) {
        return parser_error(parser, "Could not read the catalog");
    }
    return 1;
}

static int peek_char(JsonParser *parser)
{
    int c;
    if (!skip_space(parser)) return EOF;
    c = fgetc(parser->input);
    if (c != EOF && ungetc(c, parser->input) == EOF) {
        parser_error(parser, "Could not read the catalog");
        return EOF;
    }
    return c;
}

static int expect_char(JsonParser *parser, int expected)
{
    int c;
    if (!skip_space(parser)) return 0;
    c = fgetc(parser->input);
    if (c != expected) return parser_error(parser, "Invalid JSON catalog syntax");
    return 1;
}

static int append_byte(
    JsonParser *parser,
    char *output,
    size_t capacity,
    size_t *length,
    unsigned char byte
)
{
    if (output) {
        if (*length + 1 >= capacity) {
            return parser_error(parser, "A catalog string exceeds the supported length");
        }
        output[*length] = (char)byte;
    }
    (*length)++;
    return 1;
}

static int append_codepoint(
    JsonParser *parser,
    char *output,
    size_t capacity,
    size_t *length,
    unsigned long codepoint
)
{
    if (codepoint == 0) {
        return parser_error(parser, "NUL characters are not supported in catalog strings");
    }
    if (codepoint < 0x20) codepoint = ' ';

    if (codepoint <= 0x7F) {
        return append_byte(parser, output, capacity, length, (unsigned char)codepoint);
    }
    if (codepoint <= 0x7FF) {
        return append_byte(parser, output, capacity, length, (unsigned char)(0xC0 | (codepoint >> 6))) &&
            append_byte(parser, output, capacity, length, (unsigned char)(0x80 | (codepoint & 0x3F)));
    }
    if (codepoint <= 0xFFFF) {
        return append_byte(parser, output, capacity, length, (unsigned char)(0xE0 | (codepoint >> 12))) &&
            append_byte(parser, output, capacity, length, (unsigned char)(0x80 | ((codepoint >> 6) & 0x3F))) &&
            append_byte(parser, output, capacity, length, (unsigned char)(0x80 | (codepoint & 0x3F)));
    }
    return append_byte(parser, output, capacity, length, (unsigned char)(0xF0 | (codepoint >> 18))) &&
        append_byte(parser, output, capacity, length, (unsigned char)(0x80 | ((codepoint >> 12) & 0x3F))) &&
        append_byte(parser, output, capacity, length, (unsigned char)(0x80 | ((codepoint >> 6) & 0x3F))) &&
        append_byte(parser, output, capacity, length, (unsigned char)(0x80 | (codepoint & 0x3F)));
}

static int read_hex4(JsonParser *parser, unsigned long *value)
{
    int i, c;
    unsigned long result = 0;

    for (i = 0; i < 4; i++) {
        c = fgetc(parser->input);
        if (c >= '0' && c <= '9') result = (result << 4) | (unsigned long)(c - '0');
        else if (c >= 'a' && c <= 'f') result = (result << 4) | (unsigned long)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') result = (result << 4) | (unsigned long)(c - 'A' + 10);
        else return parser_error(parser, "Invalid Unicode escape in catalog");
    }
    *value = result;
    return 1;
}

static int read_json_string(
    JsonParser *parser,
    char *output,
    size_t capacity
)
{
    size_t length = 0;
    int c;

    if (!expect_char(parser, '"')) return 0;
    while ((c = fgetc(parser->input)) != EOF) {
        if (c == '"') {
            if (output) output[length] = '\0';
            return 1;
        }
        if (c < 0x20) return parser_error(parser, "Invalid control character in catalog string");

        if (c == '\\') {
            unsigned long codepoint;
            c = fgetc(parser->input);
            switch (c) {
                case '"': case '\\': case '/':
                    if (!append_byte(parser, output, capacity, &length, (unsigned char)c)) return 0;
                    continue;
                case 'b': case 'f': case 'n': case 'r': case 't':
                    if (!append_byte(parser, output, capacity, &length, ' ')) return 0;
                    continue;
                case 'u':
                    if (!read_hex4(parser, &codepoint)) return 0;
                    if (codepoint >= 0xD800 && codepoint <= 0xDBFF) {
                        unsigned long low;
                        if (fgetc(parser->input) != '\\' || fgetc(parser->input) != 'u' ||
                            !read_hex4(parser, &low) || low < 0xDC00 || low > 0xDFFF) {
                            return parser_error(parser, "Invalid Unicode surrogate in catalog");
                        }
                        codepoint = 0x10000 + ((codepoint - 0xD800) << 10) + (low - 0xDC00);
                    } else if (codepoint >= 0xDC00 && codepoint <= 0xDFFF) {
                        return parser_error(parser, "Invalid Unicode surrogate in catalog");
                    }
                    if (!append_codepoint(parser, output, capacity, &length, codepoint)) return 0;
                    continue;
                default:
                    return parser_error(parser, "Invalid escape in catalog string");
            }
        }

        if (!append_byte(parser, output, capacity, &length, (unsigned char)c)) return 0;
    }
    return parser_error(parser, "Unterminated string in catalog");
}

static int skip_value(JsonParser *parser, int depth);

static int skip_object(JsonParser *parser, int depth)
{
    int c;
    if (!expect_char(parser, '{')) return 0;
    if (peek_char(parser) == '}') {
        fgetc(parser->input);
        return 1;
    }
    for (;;) {
        if (!read_json_string(parser, NULL, 0) ||
            !expect_char(parser, ':') ||
            !skip_value(parser, depth + 1)) {
            return 0;
        }
        c = peek_char(parser);
        if (c == '}') {
            fgetc(parser->input);
            return 1;
        }
        if (!expect_char(parser, ',')) return 0;
    }
}

static int skip_array(JsonParser *parser, int depth)
{
    int c;
    if (!expect_char(parser, '[')) return 0;
    if (peek_char(parser) == ']') {
        fgetc(parser->input);
        return 1;
    }
    for (;;) {
        if (!skip_value(parser, depth + 1)) return 0;
        c = peek_char(parser);
        if (c == ']') {
            fgetc(parser->input);
            return 1;
        }
        if (!expect_char(parser, ',')) return 0;
    }
}

static int skip_primitive(JsonParser *parser)
{
    int c;
    int length = 0;

    while ((c = fgetc(parser->input)) != EOF &&
           c != ',' && c != ']' && c != '}' &&
           !isspace((unsigned char)c)) {
        length++;
    }
    if (c != EOF && ungetc(c, parser->input) == EOF) {
        return parser_error(parser, "Could not read the catalog");
    }
    if (length == 0) return parser_error(parser, "Invalid JSON value in catalog");
    return 1;
}

static int skip_value(JsonParser *parser, int depth)
{
    int c = peek_char(parser);
    if (depth > 32) return parser_error(parser, "Catalog JSON nesting is too deep");
    if (c == '"') return read_json_string(parser, NULL, 0);
    if (c == '{') return skip_object(parser, depth);
    if (c == '[') return skip_array(parser, depth);
    return skip_primitive(parser);
}

static int read_packages(JsonParser *parser, CatalogGame *game)
{
    int c;
    if (!expect_char(parser, '[')) return 0;
    if (peek_char(parser) == ']') {
        fgetc(parser->input);
        return 1;
    }

    for (;;) {
        char package[CATALOG_PACKAGE_CAP];
        if (!read_json_string(parser, package, sizeof(package))) return 0;
        if (game->package_count == 0) {
            strcpy(game->first_package, package);
        }
        if (game->package_count == INT_MAX) {
            return parser_error(parser, "Too many packages for one game");
        }
        game->package_count++;

        c = peek_char(parser);
        if (c == ']') {
            fgetc(parser->input);
            return 1;
        }
        if (!expect_char(parser, ',')) return 0;
    }
}

static int read_game(JsonParser *parser, CatalogGame *game)
{
    char key[32];
    int c;

    if (!expect_char(parser, '{')) return 0;
    for (;;) {
        if (peek_char(parser) == '}') {
            fgetc(parser->input);
            break;
        }
        if (!read_json_string(parser, key, sizeof(key)) ||
            !expect_char(parser, ':')) {
            return 0;
        }

        if (strcmp(key, "title") == 0) {
            if (!read_json_string(parser, game->title, sizeof(game->title))) return 0;
        } else if (strcmp(key, "packages") == 0) {
            if (!read_packages(parser, game)) return 0;
        } else if (strcmp(key, "publisher") == 0) {
            if (!read_json_string(parser, game->publisher, sizeof(game->publisher))) return 0;
        } else if (strcmp(key, "developer") == 0) {
            if (!read_json_string(parser, game->developer, sizeof(game->developer))) return 0;
        } else if (strcmp(key, "year") == 0) {
            if (!read_json_string(parser, game->year, sizeof(game->year))) return 0;
        } else if (strcmp(key, "players") == 0) {
            if (!read_json_string(parser, game->players, sizeof(game->players))) return 0;
        } else if (strcmp(key, "languages") == 0) {
            if (!read_json_string(parser, game->languages, sizeof(game->languages))) return 0;
        } else if (!skip_value(parser, 0)) {
            return 0;
        }

        c = peek_char(parser);
        if (c == '}') {
            fgetc(parser->input);
            break;
        }
        if (!expect_char(parser, ',')) return 0;
    }

    if (!game->title[0]) return parser_error(parser, "Every catalog entry must have a title");
    return 1;
}

void catalog_free(Catalog *catalog)
{
    if (!catalog) return;
    free(catalog->games);
    catalog->games = NULL;
    catalog->count = 0;
}

int catalog_read_json(FILE *input, Catalog *catalog, char *error, size_t error_size)
{
    JsonParser parser;
    size_t capacity = 0;
    int c;

    if (error && error_size) error[0] = '\0';
    if (!input || !catalog) {
        set_error(error, error_size, "Invalid catalog input");
        return 0;
    }
    catalog_free(catalog);
    parser.input = input;
    parser.error = error;
    parser.error_size = error_size;

    if (!expect_char(&parser, '[')) {
        if (error && error_size && error[0] == '\0') {
            set_error(error, error_size, "Catalog must be a JSON array");
        }
        goto failed;
    }

    if (peek_char(&parser) != ']') {
        for (;;) {
            CatalogGame game;
            CatalogGame *grown;
            size_t new_capacity;

            if (peek_char(&parser) != '{') {
                parser_error(&parser, "Catalog entries must be JSON objects");
                goto failed;
            }
            memset(&game, 0, sizeof(game));
            if (!read_game(&parser, &game)) goto failed;

            if ((size_t)catalog->count == capacity) {
                new_capacity = capacity ? capacity * 2 : 32;
                if (new_capacity < capacity ||
                    new_capacity > ((size_t)-1) / sizeof(*catalog->games) ||
                    catalog->count == INT_MAX) {
                    parser_error(&parser, "Catalog contains too many games");
                    goto failed;
                }
                grown = (CatalogGame *)realloc(
                    catalog->games,
                    new_capacity * sizeof(*catalog->games)
                );
                if (!grown) {
                    parser_error(&parser, "Not enough memory to load the catalog");
                    goto failed;
                }
                catalog->games = grown;
                capacity = new_capacity;
            }
            catalog->games[catalog->count++] = game;

            c = peek_char(&parser);
            if (c == ']') break;
            if (!expect_char(&parser, ',')) goto failed;
        }
    }

    if (!expect_char(&parser, ']')) goto failed;
    if (peek_char(&parser) != EOF) {
        parser_error(&parser, "Unexpected data after the catalog");
        goto failed;
    }
    if (ferror(input)) {
        parser_error(&parser, "Could not read the catalog");
        goto failed;
    }
    if (catalog->count == 0) {
        parser_error(&parser, "Catalog contains no games");
        goto failed;
    }
    return 1;

failed:
    catalog_free(catalog);
    return 0;
}
