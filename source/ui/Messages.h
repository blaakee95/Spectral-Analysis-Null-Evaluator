#pragma once

// Messages from the plugin (the editor delegate, SANE::OnIdle) to the editor's controls. Each is a plain
// struct sent by value: SendControlMsgFromDelegate copies its bytes, and the control copies them back
// out. All message tags live here so two can never collide.
//
//   tag                    payload                         receivers
//   kMsgTagDisplayFrame    analysis::DisplayFrame          spectrum overlay, phase view, delta history
//   kMsgTagTransientChunk  ui::TransientChunk              transient view, transient history
//   kMsgTagSummary         ui::SummaryMsg                  summary readout

#include <cstring>
#include <type_traits>

namespace sane::ui
{
inline constexpr int kMsgTagDisplayFrame = 1;
inline constexpr int kMsgTagTransientChunk = 2;
inline constexpr int kMsgTagSummary = 3;

/** Sends `msg` to the control tagged `ctrlTag`. `delegate`: the plugin (an iPlug2 IEditorDelegate). */
template <typename Delegate, typename T>
void sendMessage(Delegate& delegate, int ctrlTag, int msgTag, const T& msg)
{
  static_assert(std::is_trivially_copyable_v<T>, "messages are sent as raw bytes");
  delegate.SendControlMsgFromDelegate(ctrlTag, msgTag, static_cast<int>(sizeof(T)), &msg);
}

/** Copies a received message into `out` if it is a `T` sent with `expectedTag`. Returns false (leaving
    `out` alone) for any other message. */
template <typename T>
bool readMessage(int expectedTag, int msgTag, int dataSize, const void* pData, T& out)
{
  static_assert(std::is_trivially_copyable_v<T>, "messages are sent as raw bytes");
  if (msgTag != expectedTag || dataSize != static_cast<int>(sizeof(T)) || pData == nullptr)
    return false;
  std::memcpy(&out, pData, sizeof(T));
  return true;
}
} // namespace sane::ui
