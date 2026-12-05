#include "commands.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

static const char *const paths[] = {
    "./libcontracts_1." LIB_EXT,
    "./libcontracts_2." LIB_EXT,
};

struct library {
    void *handle;
    int index;
};

static int close_library(void *handle)
{
    if (dlclose(handle) != 0) {
        fprintf(stderr, "dlclose: %s\n", dlerror());
        return -1;
    }
    return 0;
}

static void *symbol(void *handle, const char *name)
{
    dlerror();
    void *address = dlsym(handle, name);
    const char *error = dlerror();
    if (error != NULL || address == NULL) {
        fprintf(stderr, "dlsym(%s): %s\n", name, error != NULL ? error : "null address");
        return NULL;
    }
    return address;
}

static int load_library(struct library *library, int index, struct contracts *api)
{
    void *handle = dlopen(paths[index], RTLD_NOW | RTLD_LOCAL);
    if (handle == NULL) {
        fprintf(stderr, "dlopen(%s): %s\n", paths[index], dlerror());
        return -1;
    }

    /* POSIX specifies that dlsym results for functions can be cast to
       the corresponding function-pointer types. */
    void *integral = symbol(handle, "SinIntegral");
    void *exp = symbol(handle, "E");
    if (integral == NULL || exp == NULL) {
        close_library(handle);
        return -1;
    }

    __extension__ const struct contracts candidate = {
        (SinIntegralFunc)integral, (EFunc)exp
    };
    if (library->handle != NULL && close_library(library->handle) != 0) {
        close_library(handle);
        return -1;
    }
    *api = candidate;
    library->handle = handle;
    library->index = index;
    return 0;
}

static void switch_library(struct contracts *api, void *data)
{
    struct library *library = data;
    if (load_library(library, 1 - library->index, api) == 0) {
        printf("Library %d\n", library->index + 1);
    } else {
        puts("Error: could not switch library");
    }
}

int main(void)
{
    struct contracts api;
    struct library library = {0};
    if (load_library(&library, 0, &api) != 0) {
        return EXIT_FAILURE;
    }
    const int result = run_commands(&api, switch_library, &library);
    if (close_library(library.handle) != 0) {
        return EXIT_FAILURE;
    }
    return result;
}
