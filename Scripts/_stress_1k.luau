-- Phase 6 Stress Test: 1,000 Concurrent Luau Actors
function onBeginPlay(self)
    local x, y, z = self:getPosition()
    self.baseZ = z
    self.phase = (x * 0.25) + (y * 0.25)
end
function onTick(self, dt: number, elapsed: number)
    local x, y, _ = self:getPosition()
    local z = (self.baseZ or 0.6) + math.sin(elapsed * 3.0 + (self.phase or 0)) * 0.35
    self:setPosition(x, y, z)
    self:rotate(0, 0, 75.0 * dt)
end
