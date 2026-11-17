CFLAGS = -std=c17 -Wall -Wextra -Werror -O2 -g

overworldd: overworld.c
	$(CC) $(CFLAGS) $< -o $@

test: overworldd
	python3 test.py
