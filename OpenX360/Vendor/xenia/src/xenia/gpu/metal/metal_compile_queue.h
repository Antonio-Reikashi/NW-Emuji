#pragma once
#include <algorithm>
#include <functional>
#include <queue>
#include <vector>

namespace metal_compile {

template <typename Job, typename Compare>
class Queue : public std::priority_queue<Job, std::vector<Job>, Compare> {
 public:
  template <typename Matches>
  void Promote(Matches matches) {
    auto it = std::find_if(this->c.begin(), this->c.end(), matches);
    if (it != this->c.end() && it->priority != 8) {
      it->priority = 8;
      std::make_heap(this->c.begin(), this->c.end(), this->comp);
    }
  }
};

}
