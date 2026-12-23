#pragma once
int setup_files(void);      // the game file is on the console, copied from a USB drive if need be; then the HD textures. 0: the player gave up
void setup_say(const char *text);           // a message, until it is answered
