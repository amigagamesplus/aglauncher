#include "../src/catalog.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static FILE *json_stream(const char *json)
{
    FILE *stream = tmpfile();
    assert(stream != NULL);
    assert(fputs(json, stream) >= 0);
    rewind(stream);
    return stream;
}

int main(int argc, char **argv)
{
    const char *valid =
        "["
        "{\"id\":\"one\",\"title\":\"A \\\"Great\\\" Game\","
        "\"packages\":[\"game_v1.lha\",\"game_v2.lha\"],"
        "\"publisher\":\"Psygnosis\",\"developer\":\"Art and Magic\","
        "\"year\":\"1992\",\"players\":\"1 - 4 (1)\",\"languages\":\"English\"},"
        "{\"title\":\"Pe\\u00f1a\",\"packages\":[]}"
        "]";
    Catalog catalog = {NULL, 0};
    char error[128];
    FILE *stream = json_stream(valid);

    assert(catalog_read_json(stream, &catalog, error, sizeof(error)));
    assert(catalog.count == 2);
    assert(strcmp(catalog.games[0].title, "A \"Great\" Game") == 0);
    assert(strcmp(catalog.games[0].first_package, "game_v1.lha") == 0);
    assert(catalog.games[0].package_count == 2);
    assert(strcmp(catalog.games[0].publisher, "Psygnosis") == 0);
    assert(strcmp(catalog.games[0].developer, "Art and Magic") == 0);
    assert(strcmp(catalog.games[0].year, "1992") == 0);
    assert(strcmp(catalog.games[0].players, "1 - 4 (1)") == 0);
    assert(strcmp(catalog.games[0].languages, "English") == 0);
    assert(strcmp(catalog.games[1].title, "Pe\xc3\xb1" "a") == 0);
    assert(catalog.games[1].package_count == 0);
    fclose(stream);
    catalog_free(&catalog);

    stream = json_stream("[{\"packages\":[]}]");
    assert(!catalog_read_json(stream, &catalog, error, sizeof(error)));
    assert(error[0] != '\0');
    assert(catalog.count == 0);
    fclose(stream);
    catalog_free(&catalog);

    if (argc == 2) {
        stream = fopen(argv[1], "r");
        assert(stream != NULL);
        assert(catalog_read_json(stream, &catalog, error, sizeof(error)));
        assert(catalog.count > 0);
        printf("Loaded %d games from %s\n", catalog.count, argv[1]);
        fclose(stream);
        catalog_free(&catalog);
    }
    return 0;
}
