CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -Icommon -Iserver

HDRS = $(wildcard common/*.h server/*.h)

all: server_bin client_bin

server_bin: server/main.c server/logger.c server/auth.c server/team.c server/match.c server/chest.c common/framing.c $(HDRS)
	$(CC) $(CFLAGS) server/main.c server/logger.c server/auth.c server/team.c server/match.c server/chest.c common/framing.c -o server_bin

client_bin: client/main.c common/framing.c $(HDRS)
	$(CC) $(CFLAGS) client/main.c common/framing.c -o client_bin

test: all
	python3 tests/test_all.py
	python3 tests/test_bugs.py
	python3 tests/test_spec.py
	python3 tests/test_fuzz.py

clean:
	rm -f *.o server/*.o client/*.o common/*.o server_bin client_bin
