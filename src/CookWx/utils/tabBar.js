const debugLog = require('./debugLog')
// Keep these native tab routes aligned with app.json; the mini-program
// CommonJS loader does not load JSON files as JavaScript modules.
const tabRoutes = ['pages/home/home', 'pages/menu/menu', 'pages/publish/publish', 'pages/messages/messages', 'pages/mine/mine']

function setHomeTabText(text) {
  if (typeof wx === 'undefined' || typeof wx.setTabBarItem !== 'function') return
  const update = () => {
    // onShow can be followed immediately by the login redirect. A non-tab
    // page has no native tab bar; wait until the UI tick and check its route.
    const pages = typeof getCurrentPages === 'function' ? getCurrentPages() : []
    const current = pages[pages.length - 1]
    if (!current || tabRoutes.indexOf(current.route) < 0) return
    const app = typeof getApp === 'function' ? getApp() : null
    if (!app || !app.globalData || !app.globalData.token) return
    wx.setTabBarItem({
      index: 0,
      text,
      fail(err) {
        const live = typeof getCurrentPages === 'function' ? getCurrentPages() : []
        if (live[live.length - 1] !== current || !app.globalData.token) return
        debugLog.warn('TAB_BAR', 'SET_HOME_TEXT_FAIL', {
          text,
          error: err && err.errMsg ? err.errMsg : String(err)
        })
      }
    })
  }
  if (typeof wx.nextTick === 'function') wx.nextTick(update)
  else update()
}

function showRefresh() {
  setHomeTabText('刷新')
}

function showHome() {
  setHomeTabText('首页')
}

module.exports = {
  showRefresh,
  showHome
}