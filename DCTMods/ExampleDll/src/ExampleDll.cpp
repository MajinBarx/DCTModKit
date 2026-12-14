// Example DLL for the DCT ModKit. Every function that Lua may call looks like this:
//   DCT_EXPORT const char* name(const char* text)
// Text is UTF-8 and ends with a zero byte. The ModKit copies the returned text at once,
// so a static std::string is fine. Return nullptr for "no answer" (nil in Lua).
#include <chrono>
#include <cstdlib>
#include <string>
#include <vector>

#define DCT_EXPORT extern "C" __declspec(dllexport)

DCT_EXPORT const char* greet(const char* name) {
  static std::string out;
  out = std::string("Hello ") + name + ", this text comes from C++";
  return out.c_str();
}

// Something Lua would be slow at: counts the primes up to a limit.
DCT_EXPORT const char* primes(const char* text) {
  static std::string out;
  const int limit = std::atoi(text);
  if (limit < 2 || limit > 10'000'000) return nullptr;
  const auto start = std::chrono::steady_clock::now();
  std::vector<bool> composite(limit + 1);
  int count = 0;
  for (int i = 2; i <= limit; ++i) {
    if (composite[i]) continue;
    ++count;
    for (long long k = 1LL * i * i; k <= limit; k += i) composite[k] = true;
  }
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  out = "{\"count\":" + std::to_string(count) + ",\"limit\":" + std::to_string(limit) + ",\"ms\":" + std::to_string(ms) + "}";
  return out.c_str();
}
