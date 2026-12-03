# Portable tests of the mail HTML preparation (src-bmMailKit/BmMailHtml.cpp):
#   make -C src-tests/html check
MAILKIT := ../../src-bmMailKit
CXX ?= g++
CXXFLAGS ?= -std=gnu++14 -Wall -Wextra -Wconversion -Werror -g -O1 -fsanitize=address,undefined
CPPFLAGS += -I$(MAILKIT)

all: MailHtmlTest

MailHtmlTest: $(MAILKIT)/BmMailHtml.cpp $(MAILKIT)/BmMailHtml.h MailHtmlTest.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -o $@ $(MAILKIT)/BmMailHtml.cpp MailHtmlTest.cpp

check: all
	./MailHtmlTest

clean:
	rm -f MailHtmlTest

.PHONY: all check clean
