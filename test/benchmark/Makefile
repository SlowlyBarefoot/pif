# Benchmarks of the core, on a virtual clock. They print a report and assert nothing, so
# "make -C test" leaves them alone and they are run on their own:
#
#   make -C test/benchmark          build and run every scenario of every benchmark
#   make -C test/benchmark summary  one line per scenario, the table to compare
#   make -C test/benchmark clean    remove build output
#
# The compiler defaults to "zig cc"; any C99 compiler works, e.g. CC=gcc.

ifeq ($(OS),Windows_NT)
  EXE := .exe
endif

ifeq ($(origin CC),default)
  CC := zig cc
endif

CFLAGS  ?= -std=c99 -O1 -g -Wall -Wextra -Wno-unused-parameter
ROOT    := ../..
INC     := -I. -I$(ROOT)/include
BUILD   := build

# bench_task_realtime: the same task set run with the loop as TM_PERIOD and as TM_REALTIME.
RT_SRC   := bench_task_realtime.c $(addprefix $(ROOT)/source/core/, pif.c pif_obj_array.c pif_task.c \
                pif_task_manager.c)
RT_DEP   := $(ROOT)/include/core/pif_task.h $(ROOT)/include/core/pif_task_manager.h pif_conf.h
RT_CASES := 0 1 2 3

BINS := $(BUILD)/bench_task_realtime_period$(EXE) $(BUILD)/bench_task_realtime_rt$(EXE)

all: run

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/bench_task_realtime_period$(EXE): $(RT_SRC) $(RT_DEP) | $(BUILD)
	$(CC) $(CFLAGS) $(INC) $(filter %.c,$^) -lm -o $@

$(BUILD)/bench_task_realtime_rt$(EXE): $(RT_SRC) $(RT_DEP) | $(BUILD)
	$(CC) $(CFLAGS) -DBENCH_REALTIME $(INC) $(filter %.c,$^) -lm -o $@

run: $(BINS)
	@for c in $(RT_CASES); do \
		./$(BUILD)/bench_task_realtime_period$(EXE) $$c; echo; \
		./$(BUILD)/bench_task_realtime_rt$(EXE) $$c; echo; \
		echo "----------------------------------------------------------------"; \
	done

# runs, cycles lost and the longest gap of each scenario, side by side.
summary: $(BINS)
	@printf "%-9s %-12s %8s %8s %10s %10s\n" scenario mode runs lost maxgap within650
	@for c in $(RT_CASES); do \
		for m in period rt; do \
			out=`./$(BUILD)/bench_task_realtime_$$m$(EXE) $$c`; \
			printf "%-9s %-12s %8s %8s %10s %10s\n" $$c \
				`[ $$m = rt ] && echo TM_REALTIME || echo TM_PERIOD` \
				"`echo \"$$out\" | awk '/^  runs /{print $$2}'`" \
				"`echo \"$$out\" | awk '/cycles lost/{print $$4}' | tr -d '()'`" \
				"`echo \"$$out\" | awk '/longest gap/{print $$3}'`" \
				"`echo \"$$out\" | sed -n 's/.*<= *650 us.*( *\([0-9.]*\)%).*/\1%/p'`"; \
		done; \
	done

clean:
	rm -rf $(BUILD)

.PHONY: all run summary clean
