# Portable IMAP engine tests. Run on Linux or Haiku:
#   make -C src-tests/imap check                       (unit tests)
#   IMAP_TEST_HOST=localhost make -C src-tests/imap check   (+ live Dovecot tests)
ENGINE := ../../src-bmDaemon/imap
CXX ?= g++
CXXFLAGS ?= -std=gnu++14 -Wall -Wextra -Werror -Wno-unused-parameter -g -O1 -fsanitize=address,undefined
CPPFLAGS += -I$(ENGINE) -I.

SRCS := $(ENGINE)/ImapParser.cpp $(ENGINE)/ImapUtil.cpp $(ENGINE)/ImapConnection.cpp ImapEngineTest.cpp

ImapEngineTest: $(SRCS) $(wildcard $(ENGINE)/*.h) TestTransports.h
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -o $@ $(SRCS)

check: ImapEngineTest
	./ImapEngineTest

clean:
	rm -f ImapEngineTest

.PHONY: check clean
