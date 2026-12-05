-- COGENT Engine v3 — Luau High-Performance Script
-- Attach this script to any Actor in Inspector -> Luau Script Component!

function onBeginPlay(self)
    local x, y, z = self:getPosition()
    self.startX = x
    self.startY = y
    self.speed = 2.0
    Debug.log("PatrolDemo started on " .. self:getName())
end

function onTick(self, dt: number, elapsed: number)
    -- Smooth patrol oscillation + spin
    local x, y, z = self:getPosition()
    local targetX = (self.startX or 0) + math.sin(elapsed * (self.speed or 2.0)) * 1.8
    self:setPosition(targetX, y, z)
    self:rotate(0, 0, 60.0 * dt)

    -- Press SPACE for a live Jolt Physics jump impulse!
    if Input.isKeyDown("SPACE") then
        self:addImpulse(0, 0, 1.5)
    end
end

function onCollision(self, other: string, impact: number, cx: number, cy: number, cz: number)
    if impact > 2.5 then
        Debug.log(self:getName() .. " hit " .. other .. " (impact=" .. string.format("%.2f", impact) .. ")")
    end
end
