#include "ble-session.h"
#include <stdio.h>

bool transport_send(const uint8_t *packet, size_t length)
{
    for (size_t i = 0; i < length; ++i) printf("%02x", (unsigned)packet[i]);
    putchar('\n');
    return true;
}

int main(void)
{
    return !(ble_reply_settings(0x40, 7, 127) && ble_reply_settings(0x40, 8, 128));
}
