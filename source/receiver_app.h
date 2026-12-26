/*
 * Connects the parts of the receiver: the radio link, the flight controller
 * port, the CRSF router, the stored settings, updates and the LEDs.
 */
#ifndef RECEIVER_APP_H
#define RECEIVER_APP_H

void receiver_app_init(void);

/* One pass of the main loop. */
void receiver_app_run(void);

#endif
