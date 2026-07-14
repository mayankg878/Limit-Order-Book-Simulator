#include "MatchingEngine.hpp"

namespace lob {

namespace {
Side opposite(Side s) { return s == Side::Buy ? Side::Sell : Side::Buy; }
}  // namespace

void MatchingEngine::match_against(Side incoming_side, uint64_t incoming_id, bool is_market,
                                    double limit_price, uint64_t& remaining_qty, uint64_t timestamp,
                                    std::vector<Trade>& trades_out) {
    const Side resting_side = opposite(incoming_side);

    while (remaining_qty > 0) {
        Order* resting = book_.best_order(resting_side);
        if (resting == nullptr) break;

        if (!is_market) {
            // A buy crosses the book only while it is willing to pay at
            // least the best ask; a sell crosses only while it is willing
            // to accept at least the best bid.
            if (incoming_side == Side::Buy && limit_price < resting->price) break;
            if (incoming_side == Side::Sell && limit_price > resting->price) break;
        }

        const uint64_t fill_qty = std::min(remaining_qty, resting->quantity);
        const double fill_price = resting->price;  // resting order sets the trade price
        const uint64_t resting_id = resting->id;
        const bool resting_filled = (fill_qty == resting->quantity);

        Trade trade;
        trade.trade_id = next_trade_id_++;
        trade.timestamp = timestamp;
        trade.price = fill_price;
        trade.quantity = fill_qty;
        trade.aggressor_order_id = incoming_id;
        trade.aggressor_side = incoming_side;
        trade.resting_order_id = resting_id;
        trade.resting_side = resting_side;
        trade.resting_order_filled = resting_filled;
        trades_out.push_back(trade);

        book_.fill_best(resting_side, fill_qty);
        remaining_qty -= fill_qty;
    }
}

std::optional<uint64_t> MatchingEngine::submit_limit_order(const Order& order,
                                                             std::vector<Trade>& trades_out) {
    uint64_t remaining = order.quantity;
    match_against(order.side, order.id, /*is_market=*/false, order.price, remaining, order.timestamp,
                  trades_out);

    if (remaining == 0) return std::nullopt;

    Order rest = order;
    rest.quantity = remaining;
    uint64_t position = book_.add_limit_order(rest);
    return position;
}

void MatchingEngine::submit_market_order(const Order& order, std::vector<Trade>& trades_out) {
    uint64_t remaining = order.quantity;
    match_against(order.side, order.id, /*is_market=*/true, 0.0, remaining, order.timestamp, trades_out);
    // Any unfilled remainder is dropped: market orders never rest.
}

}  // namespace lob
