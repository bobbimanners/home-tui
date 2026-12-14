CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -pedantic -std=c89
OBJS = ui.o model.o alerts.o mqtt.o netunix.o termunix.o
.PHONY: all clean test
all: home
home: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)
$(OBJS): home.h
clean:
	rm -f home $(OBJS) test_model test_alerts
test: home
	$(CC) $(CFLAGS) -o test_model test_model.c model.c alerts.c
	./test_model
	$(CC) $(CFLAGS) -o test_alerts test_alerts.c model.c alerts.c
	./test_alerts
	python3 test_integration.py
