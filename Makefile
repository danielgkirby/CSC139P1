CC := gcc
CFLAGS := -std=c11 -Wall -Wextra -Wpedantic -Werror -g
PYTHON ?= python3

.PHONY: all check clean

all: proclab proclab-worker

proclab: proclab.c
	$(CC) $(CFLAGS) -o $@ $<

proclab-worker: proclab-worker.c
	$(CC) $(CFLAGS) -o $@ $<

check: all
	$(PYTHON) -m unittest discover -s tests -v

clean:
	rm -f proclab proclab-worker
