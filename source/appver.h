#pragma once
/* Compares "major.minor.patch" strings; missing/non-numeric parts count as 0. Returns <0, 0, >0. */
int appver_cmp(const char *a, const char *b);
