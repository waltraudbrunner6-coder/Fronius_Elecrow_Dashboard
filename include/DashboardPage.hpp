#pragma once

#include <cstdint>

enum class Page : uint8_t { Live, Daily, History };

constexpr Page stepPage(Page page, bool forward) {
    switch (page) {
        case Page::Live: return forward ? Page::Daily : Page::History;
        case Page::Daily: return forward ? Page::History : Page::Live;
        case Page::History: return forward ? Page::Live : Page::Daily;
    }
    return Page::Live;
}
