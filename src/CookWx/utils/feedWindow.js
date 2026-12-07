'use strict'

// Keep a short backward history and enough upcoming metadata. Native media
// views have a smaller window in WXML; neither list grows with session length.
function append(feed, incoming, currentIndex, limit = 24, history = 8, deferTrim = false) {
  const current = Math.max(0, Math.min(feed.length - 1, Number(currentIndex) || 0))
  const maximum = Math.max(8, Math.min(64, Math.floor(Number(limit) || 24)))
  const previous = Math.max(1, Math.min(maximum - 4, Math.floor(Number(history) || 8)))
  const combined = feed.concat(incoming.slice(0, 6))
  const dropped = !deferTrim && combined.length > maximum ? Math.max(0, current - previous) : 0
  // A progress gesture defers reindexing, but can retain only one extra batch.
  return { feed: combined.slice(dropped, dropped + maximum + (deferTrim ? 6 : 0)), currentIndex: current - dropped, dropped }
}

module.exports = { append }