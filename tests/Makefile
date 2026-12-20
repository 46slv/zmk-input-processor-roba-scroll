CC      ?= cc
CFLAGS  ?= -Wall -Wextra -Wpedantic -Werror -std=c11 -O2

PROCESSOR_STUBS := $(wildcard stubs/*.h stubs/*/*.h stubs/*/*/*.h)
PROCESSOR_SRCS  := ../src/input_processor_roba_scroll.c \
                   ../src/roba_scroll_math.h ../src/roba_axis_lock.h \
                   ../include/zmk/roba_scroll_runtime.h $(PROCESSOR_STUBS)

RUNTIME_TARGETS := test_runtime_s0_c0 test_runtime_s0_c1 \
                   test_runtime_s1_c0 test_runtime_s1_c1

.PHONY: test clean

test: test_math test_axis_lock test_processor_off test_processor_on $(RUNTIME_TARGETS)
	./test_math
	./test_axis_lock
	./test_processor_off
	./test_processor_on
	./test_runtime_s0_c0
	./test_runtime_s0_c1
	./test_runtime_s1_c0
	./test_runtime_s1_c1

test_math: test_math.c ../src/roba_scroll_math.h ../src/roba_axis_lock.h
	$(CC) $(CFLAGS) -o $@ test_math.c

test_axis_lock: test_axis_lock.c ../src/roba_axis_lock.h
	$(CC) $(CFLAGS) -o $@ test_axis_lock.c

test_processor_off: test_processor.c $(PROCESSOR_SRCS)
	$(CC) $(CFLAGS) -Istubs -I../include -DCONFIG_ZMK_POINTING_SMOOTH_SCROLLING=0 -o $@ test_processor.c

test_processor_on: test_processor.c $(PROCESSOR_SRCS)
	$(CC) $(CFLAGS) -Istubs -I../include -DCONFIG_ZMK_POINTING_SMOOTH_SCROLLING=1 -o $@ test_processor.c

test_runtime_s0_c0: test_runtime.c $(PROCESSOR_SRCS)
	$(CC) $(CFLAGS) -Istubs -I../include -DCONFIG_ZMK_POINTING_SMOOTH_SCROLLING=0 -DCONFIG_SETTINGS=0 -o $@ test_runtime.c

test_runtime_s0_c1: test_runtime.c $(PROCESSOR_SRCS)
	$(CC) $(CFLAGS) -Istubs -I../include -DCONFIG_ZMK_POINTING_SMOOTH_SCROLLING=0 -DCONFIG_SETTINGS=1 -o $@ test_runtime.c

test_runtime_s1_c0: test_runtime.c $(PROCESSOR_SRCS)
	$(CC) $(CFLAGS) -Istubs -I../include -DCONFIG_ZMK_POINTING_SMOOTH_SCROLLING=1 -DCONFIG_SETTINGS=0 -o $@ test_runtime.c

test_runtime_s1_c1: test_runtime.c $(PROCESSOR_SRCS)
	$(CC) $(CFLAGS) -Istubs -I../include -DCONFIG_ZMK_POINTING_SMOOTH_SCROLLING=1 -DCONFIG_SETTINGS=1 -o $@ test_runtime.c

clean:
	rm -f test_math test_math.exe test_axis_lock test_axis_lock.exe \
		test_processor_off test_processor_off.exe \
		test_processor_on test_processor_on.exe \
		test_runtime_s0_c0 test_runtime_s0_c0.exe \
		test_runtime_s0_c1 test_runtime_s0_c1.exe \
		test_runtime_s1_c0 test_runtime_s1_c0.exe \
		test_runtime_s1_c1 test_runtime_s1_c1.exe
