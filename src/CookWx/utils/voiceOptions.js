const api = require('./api')
const voice = require('./voice')

// 每次进入选择页向服务器核验，结果只属于当前可见页面，不持久保存系统能力。
function refresh(page) {
  const generation = (page.voiceOptionsGeneration || 0) + 1
  page.voiceOptionsGeneration = generation
  page.setData({ voiceOptionsLoading: true, maleVoiceAvailable: false, maleVoiceStatus: '检查中' })
  return api.voiceCapabilities().then(result => {
    if (page.voiceOptionsGeneration !== generation) return
    if (!result || result.ok !== true) throw new Error(result && result.message || '语音状态获取失败')
    const available = result.maleAvailable === true
    const update = { voiceOptionsLoading: false, maleVoiceAvailable: available,
      maleVoiceStatus: available ? '' : '暂不可用' }
    if (!available && voice.getGender() === 'male') {
      voice.setGender('female')
      update.voiceGender = 'female'
      update.voiceLabel = voice.genderLabel('female')
      wx.showToast({ title: '男声暂不可用，已选择女声', icon: 'none' })
    }
    page.setData(update)
    return result
  }).catch(error => {
    if (page.voiceOptionsGeneration !== generation) return
    page.setData({ voiceOptionsLoading: false, maleVoiceAvailable: false, maleVoiceStatus: '状态获取失败' })
    // 网络失败保留用户音色偏好；下次显示页面重试，不把断线误认为系统不支持。
    return { ok: false, message: error && error.message || '语音状态获取失败' }
  })
}

function cancel(page) {
  page.voiceOptionsGeneration = (page.voiceOptionsGeneration || 0) + 1
}

function canSelect(page, gender) {
  if (gender !== 'male') return true
  if (page.data.maleVoiceAvailable && !page.data.voiceOptionsLoading) return true
  wx.showToast({ title: page.data.voiceOptionsLoading ? '正在确认男声是否可用' : '男声暂不可用', icon: 'none' })
  return false
}

module.exports = { refresh, cancel, canSelect }