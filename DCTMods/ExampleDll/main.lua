-- Calls two functions of dll/ExampleDll.dll. Build it first: src/build.ps1
local lib, reason = DCT.dll("ExampleDll.dll")
if not lib then
  -- Not allowed yet, missing or broken. The log already says why, so the mod just goes on without it.
  DCT.log("running without the DLL: %s", reason)
  return
end

DCT.log("%s", lib.call("greet", "datacenter"))

-- Text in, text out. Use JSON for more than one value.
local answer, err = lib.call("primes", "100000")
if not answer then
  DCT.warn("primes failed: %s", tostring(err))
  return
end
local result = DCT.json.decode(answer)
DCT.log("%d primes up to %d, found in %.2f ms", result.count, result.limit, result.ms)
