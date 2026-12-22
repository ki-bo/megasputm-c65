/* sprintf of the C65 runtime: the library's (__vsprintf_nofloat, 2.8 KB) does not fit the runtime window with the C heap.
 * MEGASPUTM's uses: "%d" (script.c), "%u" (util.c), "%d" inside the disk prompt (vm.c).
 * Understood: %d %u %c %s %%, no width or flags.
 */

#include <stdarg.h>
#include <stdint.h>

#pragma clang section text="code"

int sprintf(char *buffer, const char *format, ...)
{
  va_list args;
  va_start(args, format);

  char *out = buffer;
  while (*format != 0) {
    char c = *format;
    ++format;
    if (c != '%') {
      *out = c;
      ++out;
      continue;
    }

    c = *format;
    ++format;
    if (c == 'd' || c == 'u') {
      int value = va_arg(args, int);
      uint16_t number = (uint16_t)value;
      if (c == 'd' && value < 0) {
        *out = '-';
        ++out;
        number = (uint16_t)(-value);
      }

      char digits[5];
      uint8_t count = 0;
      do {
        digits[count] = '0' + (uint8_t)(number % 10);
        ++count;
        number /= 10;
      } while (number != 0);
      while (count != 0) {
        --count;
        *out = digits[count];
        ++out;
      }
    }
    else if (c == 's') {
      const char *text = va_arg(args, const char *);
      while (*text != 0) {
        *out = *text;
        ++out;
        ++text;
      }
    }
    else if (c == 'c') {
      *out = (char)va_arg(args, int);
      ++out;
    }
    else {
      *out = c;
      ++out;
    }
  }

  *out = 0;
  va_end(args);
  return out - buffer;
}
