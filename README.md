# Containers

Small re-implementations of standard library containers, written to learn how
they work on the inside. Each file is self-contained and ends with a short demo
in `main`.

## unordered_map

A hash map with separate chaining, in the spirit of `std::unordered_map`. Each
element lives in its own heap node owned by a `unique_ptr`, with a raw
back-pointer for O(1) unlinking. Supports `insert`, `operator[]`, `at`, `find`,
`contains`, `erase` by key or iterator, forward iteration, deep copy and move,
and doubles the bucket count once the load factor passes 1.

## Build

Any C++20 compiler will do, no dependencies.

```sh
g++ -std=c++20 -Wall -Wextra -o umap unordered_map.cpp && ./umap
```
