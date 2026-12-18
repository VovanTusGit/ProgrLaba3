CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -Werror -pedantic

all:
	$(CXX) $(CXXFLAGS) main.cpp -o lab3

clean:
	rm -f lab3
