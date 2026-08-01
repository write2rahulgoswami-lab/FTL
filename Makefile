CC      = gcc
CFLAGS  = -Wall -Wextra -std=c11 -O2
OBJS    = flash_sim.o ftl.o main.o

ftl_demo: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

%.o: %.c
	$(CC) $(CFLAGS) -c $<

run: ftl_demo
	./ftl_demo

clean:
	rm -f $(OBJS) ftl_demo

.PHONY: run clean
