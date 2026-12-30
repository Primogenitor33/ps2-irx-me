// A second file, which includes the header too.
#include <irxme_ram.hpp>
#include "other.hpp"
int other_counter;
int other_value(int x) { other_counter++; return x * 1001; }
