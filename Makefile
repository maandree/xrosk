.POSIX:

CONFIGFILE = config.mk
include $(CONFIGFILE)

OBJ =\
	config.o\
	menu.o\
	geometry.o\
	keyboard.o\
	output.o\
	text.o\
	tooltip.o\
	window.o\
	x.o\
	xkb.o\
	xrosk.o

HDR =\
	common.h

ARRANGEMENTS =\
	arrangements/abnt107\
	arrangements/abnt107-o\
	arrangements/ansi104\
	arrangements/ansi104-o\
	arrangements/ansi105\
	arrangements/ansi105-o\
	arrangements/iso104\
	arrangements/iso104-o\
	arrangements/iso105\
	arrangements/iso105-o\
	arrangements/jis109\
	arrangements/jis109-o\
	arrangements/ks106\
	arrangements/ks106-o\
	arrangements/x104\
	arrangements/x104-o\
	arrangements/universal\
	arrangements/universal-o\
	arrangements/common\
	arrangements/common-o\
	arrangements/special-keys\
	arrangements/media-keys\
	arrangements/ac-keys\
	arrangements/al-keys\
	arrangements/sc-keys\
	arrangements/multikeys\
	arrangements/nonkeyboard

COMMON =\
	common/sticky


ALL_CPPFLAGS = $(CPPFLAGS) $(FUZZED_CPPFLAGS)
ALL_CFLAGS   = $(CFLAGS)   $(FUZZED_CFLAGS)
ALL_LDFLAGS  = $(LDFLAGS)  $(FUZZED_LDFLAGS)


all: xrosk
$(OBJ): $(HDR)

.c.o:
	$(CC) -c -o $@ $< $(ALL_CFLAGS) $(GOV_CFLAGS) $(ALL_CPPFLAGS) $(GOV_CPPFLAGS)

xrosk: $(OBJ)
	$(CC) -o $@ $(OBJ) $(ALL_LDFLAGS) $(COV_LDFLAGS)

install: xrosk
	mkdir -p -- "$(DESTDIR)$(PREFIX)/bin"
	mkdir -p -- "$(DESTDIR)$(PREFIX)/share/xrosk/arrangements/"
	mkdir -p -- "$(DESTDIR)$(PREFIX)/share/xrosk/common/"
	mkdir -p -- "$(DESTDIR)$(MANPREFIX)/man1/"
	mkdir -p -- "$(DESTDIR)$(PREFIX)/share/applications/"
	cp -- xrosk "$(DESTDIR)$(PREFIX)/bin/"
	cp -- config "$(DESTDIR)$(PREFIX)/share/xrosk/"
	cp -- $(ARRANGEMENTS) "$(DESTDIR)$(PREFIX)/share/xrosk/arrangements/"
	cp -- $(COMMON) "$(DESTDIR)$(PREFIX)/share/xrosk/common/"
	cp -- xrosk.1 "$(DESTDIR)$(MANPREFIX)/man1/"
	cp -- xrosk.desktop "$(DESTDIR)$(PREFIX)/share/applications/"

uninstall:
	-rm -f -- "$(DESTDIR)$(PREFIX)/bin/xrosk"
	-cd -- "$(DESTDIR)$(PREFIX)/share/xrosk" && rm -f -- $(ARRANGEMENTS)
	-cd -- "$(DESTDIR)$(PREFIX)/share/xrosk" && rm -f -- $(COMMON)
	-rm -f -- "$(DESTDIR)$(PREFIX)/share/xrosk/config"
	-rm -f -- "$(DESTDIR)$(PREFIX)/share/applications/xrosk.desktop"
	-rm -f -- "$(DESTDIR)$(MANPREFIX)/man1/xrosk.1"
	-rmdir -- "$(DESTDIR)$(PREFIX)/share/xrosk/arrangements"
	-rmdir -- "$(DESTDIR)$(PREFIX)/share/xrosk/common"
	-rmdir -- "$(DESTDIR)$(PREFIX)/share/xrosk"

clean:
	-rm -f -- *.o *.a *.lo *.su *.so *.so.* *.gch
	-rm -f -- *.gcov *.gcno *.gcda *.t *.to *.f *.fo
	-rm -f -- xrosk

.SUFFIXES:
.SUFFIXES: .o .c

.PHONY: all install uninstall clean
