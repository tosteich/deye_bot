#include "../deye_ble_probe/protocol.h"
#include <assert.h>
#include <stdio.h>

int main() {
  char command[32]; deye::socCommand(command);
  assert(strcmp(command, "AT+INVDATA=8,0103024C00014465\n") == 0);
  assert(deye::handshakeValid("+ok=21521,21521"));
  assert(deye::handshakeValid("\r\n+ok=21521,21521\r\n"));
  assert(!deye::handshakeValid("+ok=21521,"));
  assert(!deye::handshakeValid("+err"));
  uint16_t soc = 999; uint8_t exception = 0;
  using deye::Result;
  assert(deye::parseSoc("+o", soc, exception) == Result::Pending);
  assert(deye::parseSoc("+ok=0103020039", soc, exception) == Result::Pending);
  assert(deye::parseSoc("\r\n+ok=01030200397856\r\n", soc, exception) == Result::Valid && soc == 57);
  assert(deye::parseSoc("+ok=0103020000B844", soc, exception) == Result::Valid && soc == 0);
  assert(deye::parseSoc("+ok=0103020065786F", soc, exception) == Result::Invalid && soc == 0);
  assert(deye::parseSoc("+ok=018302C0F1", soc, exception) == Result::Exception && exception == 2);
  assert(deye::parseSoc("+ok=02030200393C56", soc, exception) == Result::Invalid);
  assert(deye::parseSoc("+ok=01030200397800", soc, exception) == Result::Invalid);
  assert(deye::parseSoc("+ok=01030200ZZ0000", soc, exception) == Result::Invalid);
  assert(deye::parseSoc("+ok=0103020039785600", soc, exception) == Result::Invalid);
  assert(deye::parseSoc("ERR", soc, exception) == Result::Invalid);
  puts("Protocol tests passed");
}

