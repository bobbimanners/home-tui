CC ?= cc
CFLAGS ?= -O2 -Wall -pedantic -std=c89
OBJS = ui.o model.o mqtt.o netunix.o termunix.o
.PHONY: all clean test
all: home
home: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)
$(OBJS): home.h
clean:
	rm -f home $(OBJS) test_model
test: home
	$(CC) $(CFLAGS) -o test_model test_model.c model.c
	./test_model
	python3 test_integration.py
