CC      ?= gcc
CFLAGS  ?= -O2 -Wall -Wextra
PREFIX  ?= /usr/local
UNITDIR ?= /etc/systemd/system

TARGET  := touchbar-dwt

.PHONY: all clean install uninstall

all: $(TARGET)

$(TARGET): touchbar-dwt.c
	$(CC) $(CFLAGS) -o $@ $<

install: $(TARGET)
	install -Dm755 $(TARGET) $(DESTDIR)$(PREFIX)/bin/$(TARGET)
	install -Dm644 touchbar-dwt.service $(DESTDIR)$(UNITDIR)/touchbar-dwt.service

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/$(TARGET)
	rm -f $(DESTDIR)$(UNITDIR)/touchbar-dwt.service

clean:
	rm -f $(TARGET)
