#include <stdlib.h>

int main(void) {
  int *arr = malloc(1024 * sizeof(int));

  for (size_t i = 0; i < 1024; i++) {
    arr[i] = i;
  }

  free(arr);

  return 0;
}
