#include "OrderBook.hpp"

#include <cassert>

namespace lob {

uint64_t OrderBook::add_limit_order(const Order& order) {
    if (order.side == Side::Buy) {
        Level& level = bids_[order.price];
        uint64_t position = level.size();
        level.push_back(order);
        auto it = std::prev(level.end());
        index_[order.id] = Handle{Side::Buy, order.price, it};
        return position;
    } else {
        Level& level = asks_[order.price];
        uint64_t position = level.size();
        level.push_back(order);
        auto it = std::prev(level.end());
        index_[order.id] = Handle{Side::Sell, order.price, it};
        return position;
    }
}

bool OrderBook::cancel_order(uint64_t order_id) {
    auto found = index_.find(order_id);
    if (found == index_.end()) {
        return false;
    }
    const Handle handle = found->second;
    index_.erase(found);
    erase_iterator(handle.side, handle.price, handle.it);
    return true;
}

void OrderBook::erase_iterator(Side side, double price, Level::iterator it) {
    if (side == Side::Buy) {
        auto level_it = bids_.find(price);
        assert(level_it != bids_.end());
        level_it->second.erase(it);
        if (level_it->second.empty()) {
            bids_.erase(level_it);
        }
    } else {
        auto level_it = asks_.find(price);
        assert(level_it != asks_.end());
        level_it->second.erase(it);
        if (level_it->second.empty()) {
            asks_.erase(level_it);
        }
    }
}

Order* OrderBook::best_order(Side side) {
    if (side == Side::Buy) {
        if (bids_.empty()) return nullptr;
        Level& level = bids_.begin()->second;
        return level.empty() ? nullptr : &level.front();
    } else {
        if (asks_.empty()) return nullptr;
        Level& level = asks_.begin()->second;
        return level.empty() ? nullptr : &level.front();
    }
}

std::optional<double> OrderBook::best_price(Side side) const {
    if (side == Side::Buy) {
        if (bids_.empty()) return std::nullopt;
        return bids_.begin()->first;
    } else {
        if (asks_.empty()) return std::nullopt;
        return asks_.begin()->first;
    }
}

std::optional<double> OrderBook::mid_price() const {
    auto bid = best_price(Side::Buy);
    auto ask = best_price(Side::Sell);
    if (!bid || !ask) return std::nullopt;
    return (*bid + *ask) / 2.0;
}

std::optional<double> OrderBook::spread() const {
    auto bid = best_price(Side::Buy);
    auto ask = best_price(Side::Sell);
    if (!bid || !ask) return std::nullopt;
    return *ask - *bid;
}

void OrderBook::fill_best(Side side, uint64_t qty) {
    Order* front = best_order(side);
    assert(front != nullptr);
    assert(qty <= front->quantity);
    front->quantity -= qty;
    if (front->quantity == 0) {
        uint64_t id = front->id;
        auto found = index_.find(id);
        assert(found != index_.end());
        const Handle handle = found->second;
        index_.erase(found);
        erase_iterator(handle.side, handle.price, handle.it);
    }
}

uint64_t OrderBook::depth_at(Side side, double price) const {
    if (side == Side::Buy) {
        auto it = bids_.find(price);
        if (it == bids_.end()) return 0;
        uint64_t total = 0;
        for (const auto& o : it->second) total += o.quantity;
        return total;
    } else {
        auto it = asks_.find(price);
        if (it == asks_.end()) return 0;
        uint64_t total = 0;
        for (const auto& o : it->second) total += o.quantity;
        return total;
    }
}

size_t OrderBook::num_price_levels(Side side) const {
    return side == Side::Buy ? bids_.size() : asks_.size();
}

bool OrderBook::empty(Side side) const {
    return side == Side::Buy ? bids_.empty() : asks_.empty();
}

}  // namespace lob
