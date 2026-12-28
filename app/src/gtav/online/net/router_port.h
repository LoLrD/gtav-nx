#pragma once

#include "net.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>

namespace gtav::online {

class RouterPort {
 public:
  struct Search {
    uint32_t ip = 0xEFFFFFFA;
    uint16_t port = 1900;
    std::chrono::seconds lease{120};
  };

  RouterPort(uint16_t port, Search search);
  ~RouterPort();
  RouterPort(const RouterPort&) = delete;
  RouterPort& operator=(const RouterPort&) = delete;

  std::optional<uint16_t> Opened() const;

 private:
  struct Router {
    uint32_t ip = 0;
    uint16_t port = 80;
    std::string path = "/", service;
  };
  struct Answer {
    int status = 0;
    std::string body;
    uint32_t here = 0;
  };

  void Run();
  std::optional<Router> Find() const;
  std::optional<Router> Describe(const Router& where) const;
  Answer Http(const Router& router, const std::string& method, const std::string& headers, const std::string& body) const;
  Answer Ask(const Router& router, const std::string& action, const std::string& arguments) const;
  bool Forward(const Router& router, uint16_t outside);
  void Close(const Router& router);

  const uint16_t port_;
  const Search search_;
  std::atomic<uint16_t> opened_{0};
  std::atomic<bool> stop_{false};
  std::thread thread_;
};

}  // namespace gtav::online
