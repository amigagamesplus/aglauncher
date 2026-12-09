#ifndef AG_LAUNCHER_CATALOG_H
#define AG_LAUNCHER_CATALOG_H

#include <stddef.h>
#include <stdio.h>

#define CATALOG_TITLE_CAP 96
#define CATALOG_PACKAGE_CAP 96
#define CATALOG_PUBLISHER_CAP 32
#define CATALOG_DEVELOPER_CAP 32
#define CATALOG_YEAR_CAP 8
#define CATALOG_PLAYERS_CAP 16
#define CATALOG_LANGUAGES_CAP 32

typedef struct {
    char title[CATALOG_TITLE_CAP];
    char first_package[CATALOG_PACKAGE_CAP];
    char publisher[CATALOG_PUBLISHER_CAP];
    char developer[CATALOG_DEVELOPER_CAP];
    char year[CATALOG_YEAR_CAP];
    char players[CATALOG_PLAYERS_CAP];
    char languages[CATALOG_LANGUAGES_CAP];
    int package_count;
} CatalogGame;

typedef struct {
    CatalogGame *games;
    int count;
} Catalog;

int catalog_read_json(FILE *input, Catalog *catalog, char *error, size_t error_size);
void catalog_free(Catalog *catalog);

#endif
