#ifndef AG_LAUNCHER_CATALOG_H
#define AG_LAUNCHER_CATALOG_H

#include <stddef.h>
#include <stdio.h>

#define CATALOG_TITLE_CAP 96
#define CATALOG_PACKAGE_CAP 96

typedef struct {
    char title[CATALOG_TITLE_CAP];
    char first_package[CATALOG_PACKAGE_CAP];
    int package_count;
} CatalogGame;

typedef struct {
    CatalogGame *games;
    int count;
} Catalog;

int catalog_read_json(FILE *input, Catalog *catalog, char *error, size_t error_size);
void catalog_free(Catalog *catalog);

#endif
