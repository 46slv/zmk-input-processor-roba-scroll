CC      ?= cc
CFLAGS  ?= -Wall -Wextra -Wpedantic -std=c11 -O2

PROCESSOR_STUBS := $(wildcard stubs/*.h stubs/*/*.h stubs/*/*/*.h)

.PHONY: test clean

test: test_math test_axis_lock test_processor_off test_processor_on
	./test_math
	./test_axis_lock
	./test_processor_off
	./test_processor_on

test_math: test_math.c ../src/roba_scroll_math.h ../src/roba_axis_lock.h
	$(CC) $(CFLAGS) -o $@ test_math.c

test_axis_lock: test_axis_lock.c ../src/roba_axis_lock.h
	$(CC) $(CFLAGS) -o $@ test_axis_lock.c

test_processor_off: test_processor.c ../src/input_processor_roba_scroll.c ../src/roba_scroll_math.h ../src/roba_axis_lock.h $(PROCESSOR_STUBS)
	$(CC) $(CFLAGS) -Istubs -DCONFIG_ZMK_POINTING_SMOOTH_SCROLLING=0 -o $@ test_processor.c

test_processor_on: test_processor.c ../src/input_processor_roba_scroll.c ../src/roba_scroll_math.h ../src/roba_axis_lock.h $(PROCESSOR_STUBS)
	$(CC) $(CFLAGS) -Istubs -DCONFIG_ZMK_POINTING_SMOOTH_SCROLLING=1 -o $@ test_processor.c

clean:
	rm -f test_math test_math.exe test_axis_lock test_axis_lock.exe \
		test_processor_off test_processor_off.exe \
		test_processor_on test_processor_on.exe
