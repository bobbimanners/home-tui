CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -pedantic -std=c89
OBJS = ui.o model.o alerts.o mqtt.o netunix.o termunix.o
.PHONY: all clean test
all: home
home: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)
$(OBJS): home.h
clean:
	rm -f home $(OBJS) test_model test_alerts test_ui
test: home
	$(CC) $(CFLAGS) -o test_model test_model.c model.c alerts.c
	./test_model
	$(CC) $(CFLAGS) -o test_alerts test_alerts.c model.c alerts.c
	./test_alerts
	$(CC) $(CFLAGS) -o test_ui test_ui.c model.c alerts.c
	./test_ui
	python3 test_mouse.py
	python3 test_rx.py
	python3 test_refresh.py
	python3 test_integration.py
