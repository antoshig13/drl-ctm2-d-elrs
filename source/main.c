#include "receiver_app.h"

int main(void)
{
    receiver_app_init();
    for (;;)
    {
        receiver_app_run();
    }
}
