CC      ?= gcc
CFLAGS  ?= -std=c99 -O2 -Wall -Wextra -pedantic
SRC      = src/sched.c src/paging.c src/banker.c src/sync.c
LDLIBS   = -pthread

all: osight

osight: $(SRC) src/main.c src/osight.h
	$(CC) $(CFLAGS) -o $@ $(SRC) src/main.c $(LDLIBS)

# Unit tests: engine under AddressSanitizer + UBSan, threads under ASan/UBSan and
# again under ThreadSanitizer, then the independent Python cross-check.
test: osight tests/test_osight.c tests/test_sync.c $(SRC) src/osight.h
	$(CC) -std=c99 -g -Wall -Wextra -pedantic -fsanitize=address,undefined -Isrc -o test_osight tests/test_osight.c src/sched.c src/paging.c src/banker.c
	./test_osight
	$(CC) -std=c99 -g -Wall -Wextra -pedantic -fsanitize=address,undefined -Isrc -o test_sync_asan tests/test_sync.c src/sync.c -pthread
	./test_sync_asan
	$(CC) -std=c99 -g -O1 -Wall -Wextra -pedantic -fsanitize=thread -Isrc -o test_sync_tsan tests/test_sync.c src/sync.c -pthread
	./test_sync_tsan
	python3 tests/crosscheck.py

# Regenerate the data file used by the browser dashboard.
site: osight
	./osight export > web/data.js

# Copy the dashboard into docs/app so GitHub Pages can serve it.
pages: site
	cp web/index.html web/data.js docs/app/

clean:
	rm -f osight test_osight test_sync_asan test_sync_tsan

.PHONY: all test site pages clean
