// Unit tests plus a randomised differential test against ReferenceBook.
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "ob/flow.hpp"
#include "ob/order_book.hpp"
#include "ob/reference_book.hpp"

using namespace ob;

static int failures = 0, checks = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        ++checks;                                                        \
        if (!(c)) { ++failures; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } \
    } while (0)

static void test_price_time_priority() {
    OrderBook b(200, 100);
    std::vector<Fill> f;
    b.add_limit(1, Side::Sell, 101, 5, f);
    b.add_limit(2, Side::Sell, 100, 5, f);
    b.add_limit(3, Side::Sell, 100, 5, f);   // same price, later
    b.add_limit(4, Side::Buy, 101, 12, f);   // takes 2, 3, then 2 lots of 1
    CHECK(f.size() == 3);
    CHECK(f[0].maker == 2 && f[0].price == 100 && f[0].qty == 5);
    CHECK(f[1].maker == 3 && f[1].qty == 5);
    CHECK(f[2].maker == 1 && f[2].price == 101 && f[2].qty == 2);
    CHECK(b.resting_qty(1) == 3);
    CHECK(!b.resting(4));                    // fully filled, nothing rests
    CHECK(b.best_ask() == 101 && b.best_bid() == OrderBook::kNoBid);
}

static void test_partial_rest_and_best_prices() {
    OrderBook b(200, 100);
    std::vector<Fill> f;
    b.add_limit(1, Side::Sell, 105, 3, f);
    Qty rest = b.add_limit(2, Side::Buy, 106, 10, f);
    CHECK(rest == 7 && b.best_bid() == 106 && b.best_ask() == 200);
    CHECK(b.depth(Side::Buy, 106) == 7);
}

static void test_cancel_and_reduce() {
    OrderBook b(200, 100);
    std::vector<Fill> f;
    b.add_limit(1, Side::Buy, 99, 5, f);
    b.add_limit(2, Side::Buy, 99, 5, f);
    b.add_limit(3, Side::Buy, 98, 5, f);
    CHECK(b.cancel(1) && !b.cancel(1));
    CHECK(b.reduce(2, 2) && b.depth(Side::Buy, 99) == 2);
    CHECK(!b.reduce(2, 9));                  // size up is refused (would lose priority)
    CHECK(b.cancel(2) && b.best_bid() == 98);
    CHECK(b.cancel(3) && b.best_bid() == OrderBook::kNoBid && b.order_count() == 0);
}

static void test_market_order_sweeps_and_stops() {
    OrderBook b(200, 100);
    std::vector<Fill> f;
    b.add_limit(1, Side::Buy, 90, 4, f);
    b.add_limit(2, Side::Buy, 89, 4, f);
    Qty left = b.add_market(3, Side::Sell, 10, f);
    CHECK(left == 2 && f.size() == 2 && b.best_bid() == OrderBook::kNoBid);
}

static void test_ids_reused_slots() {
    OrderBook b(200, 10000);
    std::vector<Fill> f;
    for (OrderId i = 0; i < 5000; ++i) {
        b.add_limit(i, Side::Buy, 50, 1, f);
        b.cancel(i);
    }
    CHECK(b.order_count() == 0 && b.best_bid() == OrderBook::kNoBid);
}

static void test_differential(uint64_t seed, std::size_t n) {
    const Price P = 1000;
    auto ops = make_flow(n, seed, P);
    OrderBook fast(P, n + 1);
    ReferenceBook ref(P);
    std::vector<Fill> ff, fr;
    std::size_t mismatches = 0, total_fills = 0;
    for (std::size_t i = 0; i < ops.size(); ++i) {
        ff.clear();
        fr.clear();
        apply(fast, ops[i], ff);
        apply(ref, ops[i], fr);
        total_fills += ff.size();
        bool same = ff.size() == fr.size() && fast.best_bid() == ref.best_bid() &&
                    fast.best_ask() == ref.best_ask() && fast.order_count() == ref.order_count();
        for (std::size_t k = 0; same && k < ff.size(); ++k)
            same = ff[k].maker == fr[k].maker && ff[k].price == fr[k].price && ff[k].qty == fr[k].qty;
        if (same && i % 97 == 0)
            for (Price d = -5; d <= 5; ++d) {
                Price pb = fast.best_bid() + d, pa = fast.best_ask() + d;
                same = same && fast.depth(Side::Buy, pb) == ref.depth(Side::Buy, pb) &&
                       fast.depth(Side::Sell, pa) == ref.depth(Side::Sell, pa);
            }
        if (!same && ++mismatches == 1) std::printf("first mismatch at op %zu\n", i);
    }
    std::printf("differential seed=%llu ops=%zu fills=%zu mismatches=%zu\n",
                (unsigned long long)seed, n, total_fills, mismatches);
    CHECK(mismatches == 0);
    CHECK(total_fills > n / 20);              // the flow really does trade
}

int main() {
    test_price_time_priority();
    test_partial_rest_and_best_prices();
    test_cancel_and_reduce();
    test_market_order_sweeps_and_stops();
    test_ids_reused_slots();
    for (uint64_t s = 1; s <= 5; ++s) test_differential(s, 200000);
    std::printf("%d/%d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
