#include <string>
#include <vector>

class PayloadRing {
public:
  PayloadRing(size_t cap = 0);
  void push(const std::string &value);
  const std::string &operator[](size_t index) const;
  size_t size() const;
  size_t capacity() const;
  void resize(size_t newCap);

private:
  size_t m_capacity;
  std::vector<std::string> m_buffer;
  size_t m_head;
  size_t m_size;
};
