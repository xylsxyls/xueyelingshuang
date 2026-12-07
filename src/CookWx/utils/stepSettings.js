const MAX_STOVES = 8
function stoves(value) {
  return Array.isArray(value) ? [...new Set(value.map(Number).filter(id => Number.isInteger(id) && id >= 1 && id <= MAX_STOVES))].sort((a, b) => a - b) : []
}
function normalize(step) {
  const active = step.active === true || step.taskMode === 'foreground'
  const legacy = !Array.isArray(step.stoveStarts) && step.resource === 'stove'
  return { preparationSeconds: active ? 0 : (step.preparationSeconds == null ? 5 : Number(step.preparationSeconds)),
    stoveStarts: legacy ? [1] : stoves(step.stoveStarts), stoveEnds: legacy ? [1] : stoves(step.stoveEnds) }
}
function payload(step) {
  const value = normalize(step)
  if (!Number.isInteger(value.preparationSeconds) || value.preparationSeconds < (step.active ? 0 : 5) || value.preparationSeconds > 86400) throw new Error('后台前台准备须为5秒至24小时')
  return value
}
module.exports = { MAX_STOVES, normalize, payload, stoves }