const assets = require('./recipeAssets')

// 视频作者、本人与公开主页从同一昵称和头像产生显示数据。
function fromServer(value, fallback) {
  const profile = value || {}, defaults = fallback || {}
  const nickname = String(profile.nickname || defaults.nickname || defaults.account || profile.userId || defaults.userId || '厨友').trim() || '厨友'
  return Object.assign({}, profile, {
    nickname,
    avatarInitial: Array.from(nickname)[0],
    avatarUrl: assets.url(String(profile.avatarUrl || defaults.avatarUrl || '').trim())
  })
}

// Cook's business role is separate from the Account service's online/VIP state.
// Never present an old user's role while another identity is being verified.
function accountType(account, identity) {
  const state = identity || {}
  const fallback = state.userCategoryText || '连接核验中'
  if (state.userCategory === 'invalid' || !state.userId || !account || account.userId !== state.userId) return fallback
  if (account.role === 'super_admin') return '超级管理员'
  if (account.role === 'admin') return '管理员'
  return fallback
}

module.exports = { fromServer, accountType }