-- Fixture ctest te_cooker_ground_spawns (--script): module Luau cook thanh asset "scripts/hello".
-- test_script.cpp nap bytecode tu ground.pak roi goi ham global `greet`.
local count = 0
te.on("update", function(dt)
    count += 1
end)
function greet(x)
    te.log("hello", x)
    return x * 2
end
function updates()
    return count
end
