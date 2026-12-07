const api = require('./api')
const config = require('./config')

// Processing never uploads media again. Every poll is a small authenticated
// status request, with bounded backoff and account/lifecycle checks.
async function waitForVideo(videoId, owner, currentOwner, onState) {
  const began = Date.now()
  const timeout = config.VIDEO_PROCESSING_TIMEOUT_MS || 1320000
  let attempt = 0
  while (Date.now() - began <= timeout) {
    if (owner !== currentOwner()) throw new Error('账号已切换，已停止等待视频处理')
    const result = await api.getVideoProcessing({ data: { videoId }, purpose: 'video_processing',
      silentAuthFailure: true, timeout: 10000, isStale: () => owner !== currentOwner() })
    if (owner !== currentOwner()) throw new Error('账号已切换，已停止等待视频处理')
    if (!result.ok) throw new Error(result.message || '无法查询视频处理状态')
    if (onState) onState(result)
    if (result.ready) return result
    if (!['queued', 'processing', 'busy'].includes(result.processingState)) throw new Error(result.message || '视频处理失败，请稍后重试')
    const delay = Math.min(config.VIDEO_PROCESSING_POLL_MAX_MS || 10000,
      Math.max(3000, Number(result.retryAfterMilliseconds) || 3000) * Math.pow(1.4, attempt++))
    await new Promise(resolve => setTimeout(resolve, delay))
  }
  throw new Error('视频仍在后台处理中，请稍后重试发布')
}

module.exports = { waitForVideo }