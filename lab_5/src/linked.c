#include "commands.h"

int main(void)
{
    struct contracts api = {SinIntegral, E};
    return run_commands(&api, 0, 0);
}
