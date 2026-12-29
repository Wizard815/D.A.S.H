// Bluetooth LE peripheral: one bonded phone, paired with a passkey shown on the watch.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    void (*frame)(const char *text);   // one frame from the paired phone (NimBLE task)
    void (*passkey)(uint32_t code);    // show this code; 0 means pairing is over
    void (*subscribed)(void);          // the phone is listening for our frames
} link_ble_callbacks_t;

bool link_ble_start(const link_ble_callbacks_t *callbacks);
bool link_ble_send(const char *frame);

#ifdef __cplusplus
}
#endif
