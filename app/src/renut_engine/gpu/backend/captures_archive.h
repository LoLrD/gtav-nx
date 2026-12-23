#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace renut::gpu::captures {

void Put(std::string name, std::vector<uint8_t> data);
void Put(std::string name, const std::string &text);
void WaitForRoom();
bool Writing();
void Finish();

}  // namespace renut::gpu::captures
