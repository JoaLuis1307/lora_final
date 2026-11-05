#ifndef COMMAND_SERVICE_H
#define COMMAND_SERVICE_H

#include <Arduino.h>

void command_init();
bool command_reboot_pending();
void command_check();
unsigned long command_get_interval();

#endif
