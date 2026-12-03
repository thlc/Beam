# Portable IMAP engine tests. Run on Linux or Haiku:
#   make -C src-tests/imap check                            (unit tests)
#   IMAP_TEST_HOST=localhost make -C src-tests/imap check   (+ live Dovecot tests)
ENGINE := ../../src-bmDaemon/imap
CXX ?= g++
CXXFLAGS ?= -std=gnu++14 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-result -g -O1 -fsanitize=address,undefined -pthread
CPPFLAGS += -I$(ENGINE) -I.

CORE := $(ENGINE)/ImapParser.cpp $(ENGINE)/ImapUtil.cpp $(ENGINE)/ImapConnection.cpp
SESSION := $(CORE) $(ENGINE)/ImapState.cpp $(ENGINE)/ImapSession.cpp
HEADERS := $(wildcard $(ENGINE)/*.h) TestTransports.h

all: ImapEngineTest ImapSessionTest

ImapEngineTest: $(CORE) ImapEngineTest.cpp $(HEADERS)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -o $@ $(CORE) ImapEngineTest.cpp $(LDLIBS)

ImapSessionTest: $(SESSION) ImapSessionTest.cpp $(HEADERS)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -o $@ $(SESSION) ImapSessionTest.cpp $(LDLIBS)

check: all
	./ImapEngineTest
	./ImapSessionTest

# parser/connection fuzzer (clang libFuzzer, Linux)
FUZZCXX ?= clang++-19
ImapFuzz: $(CORE) ImapFuzz.cpp $(HEADERS)
	$(FUZZCXX) $(CPPFLAGS) -std=gnu++14 -g -O1 -fsanitize=fuzzer,address,undefined \
		-fno-sanitize-recover=undefined -o $@ $(CORE) ImapFuzz.cpp

fuzz: ImapFuzz

clean:
	rm -f ImapEngineTest ImapSessionTest ImapFuzz

.PHONY: all check clean fuzz
