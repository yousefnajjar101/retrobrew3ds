#pragma once
/* QR scanning with the outer camera. Modal: runs its own loop until a web address is found or the
   user cancels. Writes the decoded http(s) text to out and returns true; returns false on B / Cancel,
   or if the camera can't be used (it then reports "Camera not available" through app_status). */
#include <stdbool.h>
#include <stddef.h>

bool qr_scan(char *out, size_t n);
