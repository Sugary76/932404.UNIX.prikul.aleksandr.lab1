CXX := g++
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra
LDLIBS := -lcrypto
TARGET := dedup
SRC := dedup.cpp

all: $(TARGET)

$(TARGET): $(SRC)
	$(CXX) $(CXXFLAGS) $(SRC) -o $(TARGET) $(LDLIBS)

clean:
	rm -f $(TARGET)

.PHONY: all clean