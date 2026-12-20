#include <stdio.h>
#include <string.h>

int main(void) {
  char buf[64];

  snprintf(buf, sizeof(buf), "%.0f", 435590.4);
  if (strcmp(buf, "435590") != 0) {
    return 1;
  }
  snprintf(buf, sizeof(buf), "%.0f", 155511.0);
  if (strcmp(buf, "155511") != 0) {
    return 6;
  }
  snprintf(buf, sizeof(buf), "%.0f", 0.4);
  if (strcmp(buf, "0") != 0) {
    return 2;
  }
  snprintf(buf, sizeof(buf), "%.0f", 1.6);
  if (strcmp(buf, "2") != 0) {
    return 3;
  }
  snprintf(buf, sizeof(buf), "%.0e", 12.3);
  if (strchr(buf, '.') != NULL) {
    return 4;
  }
  snprintf(buf, sizeof(buf), "%.1f", 1.25);
  if (strcmp(buf, "1.3") != 0 && strcmp(buf, "1.2") != 0) {
    return 5;
  }
  return 0;
}
