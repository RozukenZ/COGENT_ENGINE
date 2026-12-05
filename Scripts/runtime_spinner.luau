local M = {}
function M.onTick(actorId, dt, t)
    Actor.rotate(actorId, 0.0, 0.0, 45.0 * dt)
end
return M
