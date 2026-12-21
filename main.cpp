#include "array.hpp"
#include "deque.hpp"
#include "forward_list.hpp"
#include "map.hpp"
#include "ring_buffer.hpp"
#include "unordered_map.hpp"
#include "vector.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <iostream>
#include <iterator>
#include <ranges>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

// the iterators are the real thing, checked at compile time
using VI = koen::vector<int>;
static_assert(std::contiguous_iterator<VI::iterator>);
static_assert(std::contiguous_iterator<VI::const_iterator>);
static_assert(std::ranges::contiguous_range<VI>);
static_assert(std::is_same_v<std::iter_value_t<VI::const_iterator>, int>);
static_assert(std::is_convertible_v<VI::iterator, VI::const_iterator>);
static_assert(!std::is_convertible_v<VI::const_iterator, VI::iterator>);
static_assert(!std::is_constructible_v<VI::iterator, int*>);
static_assert(sizeof(VI::iterator) == sizeof(int*));

// array works during constant evaluation and is exactly its elements
constexpr koen::array<int, 3> ca{1, 2, 3};
static_assert(ca.size() == 3 && !ca.empty());
static_assert(ca[0] == 1 && ca.front() == 1 && ca.back() == 3);
static_assert(ca == koen::array<int, 3>{1, 2, 3});
static_assert(std::is_aggregate_v<koen::array<int, 3>>);
static_assert(sizeof(koen::array<int, 4>) == 4 * sizeof(int));

template <typename C>
void print(const char* label, const C& c) {
    std::cout << "  " << label;
    for (const auto& x : c) std::cout << x << ' ';
    std::cout << "(size " << c.size() << ")\n";
}

template <typename V>
void show(const char* label, const V& v) {
    std::cout << "  " << label;
    for (const auto& x : v) std::cout << x << ' ';
    std::cout << "(size " << v.size() << ", cap " << v.capacity() << ")\n";
}

struct alignas(64) Over { int x; };

void array_demo() {
    std::cout << "== array ==\n";

    koen::array<int, 5> a{4, 1, 3};        // unlisted elements are value-initialized
    print("array<int, 5>{4, 1, 3}: ", a);

    koen::array<int, 5> b = a;             // rule of zero: element-wise copy
    b[0] = 99;
    std::cout << "  b[0] = " << b[0] << ", a[0] still " << a[0]
              << ", a == b: " << std::boolalpha << (a == b) << '\n';

    a = koen::array<int, 5>{4, 1, 3, 5, 2};
    std::sort(a.begin(), a.end());         // pointers are iterators
    print("std::sort:         ", a);

    try {
        a.at(5) = 0;
    } catch (const std::out_of_range& e) {
        std::cout << "  at(5): " << e.what() << '\n';
    }

    a.fill(7);
    print("fill(7):           ", a);
}

void vector_demo() {
    std::cout << "\n== vector ==\n";

    koen::vector<int> braces{3, 0};   // list ctor: {3, 0}
    koen::vector<int> parens(3, 0);   // fill ctor: three zeros
    show("vector<int>{3, 0}: ", braces);
    show("vector<int>(3, 0): ", parens);

    koen::vector<int> v;
    for (int i = 1; i <= 8; ++i) v.push_back(i);
    show("eight push_backs:  ", v);

    koen::vector<int> copy = v;
    copy[0] = 999;
    std::cout << "  copy[0] = " << copy[0] << ", v[0] still " << v[0] << '\n';

    koen::vector<int> moved = std::move(v);
    std::cout << "  after move: moved.size() = " << moved.size()
              << ", v.size() = " << v.size() << '\n';

    koen::vector<std::string> words;
    words.emplace_back(5, 'a');
    words.push_back("hello");
    show("emplace_back:      ", words);

    koen::vector<int> r = {1, 2, 3};
    r.resize(6);
    show("resize(6):         ", r);
    r.resize(2);
    show("resize(2):         ", r);

    koen::vector<int> s = {10, 20, 40};
    s.insert(s.begin() + 2, 30);
    s.erase(s.begin());
    show("insert, erase:     ", s);

    koen::vector<int> p1 = {1, 2, 3}, p2 = {1, 2, 4};
    std::cout << std::boolalpha
              << "  {1,2,3} < {1,2,4}: " << (p1 < p2)
              << ", == : " << (p1 == p2) << '\n';

    // arguments that point into the vector itself survive reallocation
    koen::vector<int> sr = {7};
    sr.push_back(sr[0]);
    koen::vector<int> si = {10, 20, 30, 40};
    si.insert(si.begin(), si[2]);
    koen::vector<std::string> sz = {"keep"};
    sz.resize(3, sz[0]);
    show("push_back(v[0]):   ", sr);
    show("insert(begin, v[2]): ", si);
    show("resize(3, v[0]):   ", sz);

    koen::vector<Over> ov;
    ov.push_back(Over{42});
    std::cout << "  &ov[0] % 64 = " << reinterpret_cast<std::uintptr_t>(&ov[0]) % 64 << '\n';

    // the standard library takes our iterators
    koen::vector<int> lib = {5, 3, 9, 1, 7};
    std::sort(lib.begin(), lib.end());
    show("std::sort:         ", lib);
    std::cout << "  ranges::find(7) at index " << (std::ranges::find(lib, 7) - lib.begin()) << '\n';
    std::cout << "  reversed: ";
    for (auto it = lib.rbegin(); it != lib.rend(); ++it) std::cout << *it << ' ';
    std::cout << '\n';

    // range constructor from an input-only iterator (braces: parentheses would be a function declaration)
    std::istringstream text("40 50 60");
    koen::vector<int> from_stream{std::istream_iterator<int>(text), std::istream_iterator<int>()};
    show("from istream:      ", from_stream);

    koen::vector<int> five(5);
    five.assign({4, 5, 6});
    five.insert(five.begin() + 1, 2, 0);
    five.insert(five.end(), from_stream.begin(), from_stream.end());
    five.insert(five.begin() + 3, five.begin(), five.begin() + 2);   // from itself
    show("assign + inserts:  ", five);
    five.shrink_to_fit();
    show("shrink_to_fit:     ", five);
}

void unordered_map_demo() {
    std::cout << "\n== unordered_map ==\n";

    koen::unordered_map<std::string, int> votes{{"mango", 2}, {"apple", 1}, {"pear", 1}};
    votes["cherry"] = 3;

    auto [it, inserted] = votes.insert({"mango", 999});   // already there
    std::cout << "  re-insert mango: inserted=" << std::boolalpha << inserted
              << ", value still " << it->second << '\n';

    for (const auto& [fruit, n] : votes)   // order is whatever the hashes say
        std::cout << "  " << fruit << " -> " << n << '\n';

    std::cout << "  contains(durian): " << votes.contains("durian") << '\n';

    for (auto pos = votes.begin(); pos != votes.end();)
        pos = (pos->second < 2) ? votes.erase(pos) : std::next(pos);
    std::cout << "  after erasing single votes: size " << votes.size()
              << ", buckets " << votes.bucket_count()
              << ", load " << votes.load_factor() << '\n';

    koen::unordered_map<std::string, int> copy = votes;
    copy["kiwi"] = 5;
    std::cout << "  copy has " << copy.size() << ", original still " << votes.size() << '\n';
}

void map_demo() {
    std::cout << "\n== map ==\n";

    koen::map<std::string, int> votes{{"mango", 2}, {"apple", 1}, {"pear", 1}};
    votes["cherry"] = 3;

    for (const auto& [fruit, n] : votes)   // in-order, so sorted
        std::cout << "  " << fruit << " -> " << n << '\n';

    for (auto pos = votes.begin(); pos != votes.end();)
        pos = (pos->second < 2) ? votes.erase(pos) : std::next(pos);
    std::cout << "  after erasing single votes: size " << votes.size()
              << ", largest key " << (--votes.end())->first << '\n';
}

void deque_demo() {
    std::cout << "\n== deque ==\n";

    koen::deque<int> d;
    for (int i = 1; i <= 4; ++i) { d.push_back(i); d.push_front(-i); }
    print("push both ends:    ", d);

    d.insert(d.begin() + 4, 0);
    d.erase(d.begin(), d.begin() + 2);
    print("insert, erase:     ", d);

    std::sort(d.begin(), d.end(), std::greater<>{});   // random-access iterators
    print("sorted descending: ", d);

    koen::deque<std::string> big;
    for (int i = 0; i < 1000; ++i) big.push_front(std::to_string(i));
    std::cout << "  1000 push_fronts of strings: " << big.allocated_blocks()
              << " blocks, map of " << big.map_capacity() << ", front " << big.front() << '\n';
}

void forward_list_demo() {
    std::cout << "\n== forward_list ==\n";

    koen::forward_list<int> l{1, 2, 3};
    l.push_front(0);
    l.push_back(4);
    print("push both ends:    ", l);
    l.reverse();
    print("reverse:           ", l);
    l.pop_front();
    l.pop_back();
    print("pop both ends:     ", l);

    koen::forward_list<int> big;
    for (int i = 0; i < 1'000'000; ++i) big.push_back(i);
    big.reverse();
    std::cout << "  a million nodes: front " << big.front() << ", back " << big.back() << '\n';
}   // big dies here, iteratively

void ring_buffer_demo() {
    std::cout << "\n== ring_buffer ==\n";

    koen::ring_buffer<int, 4> rb{1, 2, 3};
    rb.push(4);
    rb.push(5);                            // full: 1 is overwritten
    std::cout << "  push 1..5 into capacity 4: ";
    for (std::size_t i = 0; i < rb.size(); ++i) std::cout << rb.get_by_value(i) << ' ';
    std::cout << "(front " << rb.blocking_front() << ", back " << rb.blocking_back()
              << ", full " << std::boolalpha << rb.full() << ")\n";

    try {
        rb.get_by_value(4);
    } catch (const std::out_of_range& e) {
        std::cout << "  get_by_value(4): " << e.what() << '\n';
    }

    // a consumer blocks on the empty buffer until the producer pushes
    koen::ring_buffer<int, 8> queue;
    std::vector<int> received;
    {
        std::jthread consumer([&] {
            for (int i = 0; i < 5; ++i) received.push_back(queue.blocking_pop());
        });
        for (int i = 10; i < 15; ++i) queue.push(i);
    }   // consumer joins here
    std::cout << "  consumer popped: ";
    for (int x : received) std::cout << x << ' ';
    std::cout << "(queue empty " << queue.empty() << ")\n";
}

int main() {
    array_demo();
    vector_demo();
    unordered_map_demo();
    map_demo();
    deque_demo();
    forward_list_demo();
    ring_buffer_demo();
}
