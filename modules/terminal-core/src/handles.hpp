#pragma once

#include <ghostty/vt.h>

#include <memory>
#include <type_traits>

namespace terminal_core::detail {

// The library's handles are pointers with a free function each.
template <auto Free>
struct Release {
    template <typename T>
    void operator()(T* handle) const
    {
        Free(handle);
    }
};
template <typename Handle, auto Free>
using UniqueHandle = std::unique_ptr<std::remove_pointer_t<Handle>, Release<Free>>;

using TerminalHandle = UniqueHandle<GhosttyTerminal, ghostty_terminal_free>;
using RenderStateHandle = UniqueHandle<GhosttyRenderState, ghostty_render_state_free>;
using RowIteratorHandle = UniqueHandle<GhosttyRenderStateRowIterator, ghostty_render_state_row_iterator_free>;
using RowCellsHandle = UniqueHandle<GhosttyRenderStateRowCells, ghostty_render_state_row_cells_free>;
using ImageIteratorHandle = UniqueHandle<GhosttyRenderStateImageIterator, ghostty_render_state_image_iterator_free>;
using KeyEncoderHandle = UniqueHandle<GhosttyKeyEncoder, ghostty_key_encoder_free>;
using KeyEventHandle = UniqueHandle<GhosttyKeyEvent, ghostty_key_event_free>;
using MouseEncoderHandle = UniqueHandle<GhosttyMouseEncoder, ghostty_mouse_encoder_free>;
using MouseEventHandle = UniqueHandle<GhosttyMouseEvent, ghostty_mouse_event_free>;

// Creating any of them fails only when memory runs out.
template <typename Unique, typename Create>
Unique create(Create create)
{
    typename Unique::pointer handle = nullptr;
    if (create(nullptr, &handle) != GHOSTTY_SUCCESS)
        throw std::bad_alloc();
    return Unique(handle);
}

inline bool mode(GhosttyTerminal terminal, GhosttyMode mode)
{
    GhosttyTerminalModeConfig config{mode, false};
    ghostty_terminal_get(terminal, GHOSTTY_TERMINAL_DATA_MODE, &config);
    return config.value;
}

} // namespace terminal_core::detail
