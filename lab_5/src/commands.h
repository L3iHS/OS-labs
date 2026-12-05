#ifndef COMMANDS_H
#define COMMANDS_H

#include "contracts.h"

struct contracts {
    SinIntegralFunc integral;
    EFunc exp;
};

typedef void (*SwitchFunc)(struct contracts *, void *);

int run_commands(struct contracts *api, SwitchFunc switch_library, void *data);

#endif
