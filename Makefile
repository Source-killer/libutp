OBJS     = src/utp_internal.o src/utp_utils.o src/utp_hash.o src/utp_callbacks.o src/utp_api.o src/utp_packedsockaddr.o src/utp_icmp.o
CFLAGS   = -Wall -DPOSIX -g -fno-exceptions $(OPT)
OPT ?= -O3
CXXFLAGS = $(CFLAGS) -fPIC -fno-rtti
CC       = gcc
CXX      = g++

CXXFLAGS += -Wno-sign-compare
CXXFLAGS += -fpermissive

# Uncomment to enable a few extra sanity checks
#CFLAGS += -D_DEBUG

# Uncomment to enable debug logging
#CFLAGS += -DUTP_DEBUG_LOGGING

# Dynamically determine if librt is available.  If so, assume we need to link
# against it for clock_gettime(2).  This is required for clean builds on OSX;
# see <https://github.com/bittorrent/libutp/issues/1> for more.  This should
# probably be ported to CMake at some point, but is suitable for now.
lrt := $(shell echo 'int main() {}' | $(CC) -xc -o /dev/null - -lrt >/dev/null 2>&1; echo $$?)
ifeq ($(strip $(lrt)),0)
  LDFLAGS += -lrt
endif

all: libutp.so libutp.a ucat ucat-static

libutp.so: $(OBJS)
	$(CXX) $(CXXFLAGS) -o libutp.so -shared $(OBJS)

libutp.a: $(OBJS)
	ar rvs libutp.a $(OBJS)

ucat: ucat.o libutp.so
	$(CC) $(CFLAGS) -o ucat ucat.o -L. -lutp $(LDFLAGS)

ucat-static: ucat.o libutp.a
	$(CXX) $(CXXFLAGS) -o ucat-static ucat.o libutp.a $(LDFLAGS)

clean:
	rm -f *.o src/*.o libutp.so libutp.a ucat ucat-static

tags: $(shell ls src/*.cpp src/*.h)
	rm -f tags
	ctags src/*.cpp src/*.h

anyway: clean all
.PHONY: clean all anyway
