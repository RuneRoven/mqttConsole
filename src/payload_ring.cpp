#include "payload_ring.hpp"

PayloadRing::PayloadRing(size_t cap)
    : m_capacity(cap), m_buffer(cap), m_head(0), m_size(0) {}
void PayloadRing::push(const std::string &value) {
  if (m_capacity == 0)
    return;

  // compute index of previous stored item
  size_t prev = (m_head + m_capacity - 1) % m_capacity;

  // suppress duplicates
  if (m_size > 0 && m_buffer[prev] == value)
    return;

  // write new value
  m_buffer[m_head] = value;

  // advance head
  m_head = (m_head + 1) % m_capacity;

  // increase size up to capacity
  if (m_size < m_capacity)
    m_size++;
}

const std::string &PayloadRing::operator[](size_t index) const {
  size_t physicalIndex = (m_head + m_capacity - 1 - index) % m_capacity;
  return m_buffer[physicalIndex];
}

size_t PayloadRing::size() const { return m_size; }
size_t PayloadRing::capacity() const { return m_capacity; }
void PayloadRing::resize(size_t newCap) {
  if (newCap == m_capacity)
    return;

  std::vector<std::string> newBuf(newCap);

  size_t copyCount = std::min(m_size, newCap);
  for (size_t i = 0; i < copyCount; i++) {
    newBuf[i] = (*this)[copyCount - 1 - i];
  }

  m_buffer = std::move(newBuf);
  m_capacity = newCap;
  m_size = copyCount;
  m_head = (newCap > 0) ? (copyCount % newCap) : 0;
}
