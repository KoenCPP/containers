# containers

A from-scratch reimplementation of a few C++ standard library containers,
header-only, in namespace `koen`. Written to understand how they work on the
inside, not to replace the real thing.

## What's implemented

- `vector.hpp`: `koen::vector<T>`. A raw aligned buffer plus a size, with an
  iterator class that satisfies `std::contiguous_iterator`, so `std::sort`,
  `std::ranges` and friends accept it. Geometric growth, copy-and-swap
  assignment, `insert`/`emplace`/`erase` of single elements and ranges,
  `assign`, `resize`, `reserve`, `shrink_to_fit`, `==` and `<=>`. Strong
  exception guarantee on every growing path, and arguments that point into
  the vector itself (`v.push_back(v[0])`) survive reallocation.
- `deque.hpp`: `koen::deque<T, BlockSize>`. The real `std::deque` layout:
  fixed-size blocks plus a map of block pointers, so pushing at either end
  never moves an element. Random-access iterators, `emplace`/`insert`/`erase`
  in the middle shifting the shorter side, bulk insert via `std::rotate`.
- `map.hpp`: `koen::map<Key, T, Compare>`. A binary search tree with
  `unique_ptr`-owned children and a raw parent pointer. Bidirectional
  iterators (in-order, so sorted), `insert`, `operator[]`, `at`, `find`,
  `erase` by relinking, iterative `clear`. No balancing.
- `unordered_map.hpp`: `koen::unordered_map<Key, T, Hash, KeyEqual>`. A hash
  map with separate chaining; every element lives in its own heap node owned
  by a `unique_ptr`, with a raw back-pointer for O(1) unlinking. `insert`,
  `operator[]`, `at`, `find`, `contains`, `erase` by key or iterator, forward
  iteration, deep copy and move, rehash at load factor 1.
- `forward_list.hpp`: `koen::forward_list<T>`. Singly linked, every node owns
  its successor through a `unique_ptr`, with an observing tail pointer for
  O(1) `push_back`. `reverse` relinks without touching a single `T`, and
  teardown is iterative so a million nodes do not overflow the stack.

`main.cpp` runs a short demo of each.

## Goals and non-goals

The goal is readable code that gets ownership, exception safety and the
iterator machinery right. No allocators, no hash-policy tuning, no attempt to
match the performance of libstdc++ or the MSVC STL.

## Build

Any C++20 compiler, no dependencies.

```sh
g++ -std=c++20 -Wall -Wextra -fsanitize=address,undefined main.cpp -o containers && ./containers
```

Or with CMake:

```sh
cmake -B build && cmake --build build --config Release
```
