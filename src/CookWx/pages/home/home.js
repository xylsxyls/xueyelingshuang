const api = require('../../utils/api')
const menuActions = require('../../utils/menuActions')
const socialActions = require('../../utils/socialActions')
const presentation = require('../../utils/videoPresentation')
const config = require('../../utils/config')
const debugLog = require('../../utils/debugLog')
const tabBar = require('../../utils/tabBar')
const personalizationSync = require('../../utils/cookPersonalizationSync')
const readRecovery = require('../../utils/pageRecovery')
const feedWindow = require('../../utils/feedWindow')

function normalizeVideoId(videoId) {
  const text = videoId === undefined || videoId === null ? '' : String(videoId)
  if (text.indexOf('feed_') === 0) return text.slice(5)
  return text
}

function numberOrDefault(value, defaultValue) {
  const numberValue = Number(value)
  return isFinite(numberValue) ? numberValue : defaultValue
}

function clampProgressValue(value) {
  return Math.max(0, Math.min(1000, numberOrDefault(value, 0)))
}

function secondsFromProgress(durationSeconds, progressValue) {
  const duration = numberOrDefault(durationSeconds, 0)
  if (duration <= 0) return 0
  return Math.max(0, Math.min(duration, duration * clampProgressValue(progressValue) / 1000))
}

function progressPercentFromValue(value) {
  return clampProgressValue(value) / 10
}

function formatVideoSeconds(seconds, clockStyle) {
  const safeSeconds = Math.max(0, Math.floor(numberOrDefault(seconds, 0)))
  if (clockStyle || safeSeconds >= 60) {
    const minutes = Math.floor(safeSeconds / 60)
    const remainSeconds = safeSeconds % 60
    return `${minutes}:${remainSeconds < 10 ? '0' : ''}${remainSeconds}`
  }
  return `${safeSeconds}秒`
}

function formatProgressHint(currentSeconds, durationSeconds) {
  const duration = Math.max(0, Math.floor(numberOrDefault(durationSeconds, 0)))
  const current = Math.max(0, Math.min(duration || Number.MAX_SAFE_INTEGER, Math.floor(numberOrDefault(currentSeconds, 0))))
  const clockStyle = duration >= 60 || current >= 60
  return `${formatVideoSeconds(current, clockStyle)}/${formatVideoSeconds(duration, clockStyle)}`
}

function firstDisplayChar(text, fallback) {
  const value = text === undefined || text === null ? '' : String(text).trim()
  if (!value) return fallback || ''
  return value.charAt(0)
}

Page({
  data: {
    tabs: ['推荐', '精选', '关注', '好友'],
    activeTab: '推荐',
    feed: [],
    pageVisible: false,
    currentIndex: 0,
    error: '',
    loading: false,
    loadingMore: false,
    buyingRecipeId: '',
    videoPaused: false,
    videoDurationSeconds: 0,
    videoCurrentSeconds: 0,
    videoProgressValue: 0,
    videoProgressPercent: 0,
    showProgressHint: false,
    progressHintText: '',
    posterPreloadList: []
  },

  onReady() {
    // The normal entry is login. A developer-selected Home entry must wait
    // for its initial render before leaving the page.
    if (!api.token()) wx.reLaunch({ url: '/pages/auth/login/login' })
  },

  onShow() {
    if (!api.token()) return
    tabBar.showRefresh()
    const restoredFromOtherTab = this.homeHidden === true && (this.data.feed || []).length > 0
    if (restoredFromOtherTab) {
      this.suppressNextHomeTabRefreshUntil = Date.now() + 1200
      this.resumeVideo = { key: (this.data.feed[this.data.currentIndex] || {}).feedKey,
        position: this.data.videoCurrentSeconds || 0 }
    }
    this.homeHidden = false
    this.pageActive = true
    this.setData({ pageVisible: true })
    readRecovery.watch(this, () => {
      if (!(this.data.feed || []).length) {
        this.loadRequestId = (this.loadRequestId || 0) + 1
        this.setData({ loading: false, error: '' }, () => this.loadData())
      }
    })
    personalizationSync.showPending(getApp(), wx, api, { isActive: () => this.pageActive !== false })
    this.transitionSourceIndex = -1
    this.logUserAction('PAGE_SHOW', {
      currentIndex: this.data.currentIndex,
      feedCount: (this.data.feed || []).length,
      restoredFromOtherTab
    })
    this.applyGlobalFollowState()
    this.refreshCurrentInteractions()
    if (!this.data.feed.length) this.loadData()
    else {
      this.prefetchPosterImages(this.data.currentIndex)
      this.activateCurrentVideoSource(this.data.currentIndex, () => {
        this.syncVideoPlayback({ restorePosition: true })
      })
    }
  },

  onTabItemTap() {
    const now = Date.now()
    const suppressRefresh = this.homeHidden === true ||
      (this.suppressNextHomeTabRefreshUntil && now < this.suppressNextHomeTabRefreshUntil)
    this.logUserAction('TAB_ITEM_TAP', {
      activeTab: this.data.activeTab,
      currentIndex: this.data.currentIndex,
      suppressRefresh: !!suppressRefresh
    })
    if (suppressRefresh) {
      this.homeHidden = false
      this.suppressNextHomeTabRefreshUntil = 0
      return
    }
    this.loadData()
  },

  onHide() {
    readRecovery.stop(this)
    this.pageActive = false
    this.homeHidden = true
    this.hiddenAtMilliseconds = Date.now()
    this.loadRequestId = (this.loadRequestId || 0) + 1
    this.transitionSourceIndex = -1
    this.pendingSeek = null
    this.progressDragging = false
    this.clearPosterPrefetchRequests()
    this.pauseAllVideos(true)
    const hidden = { pageVisible: false, loading: false, loadingMore: false, showProgressHint: false, progressHintText: '', posterPreloadList: [] }
    if ((this.data.feed || [])[this.data.currentIndex]) hidden[`feed[${this.data.currentIndex}].videoFrameReady`] = false
    this.setData(hidden)
    this.logUserAction('PAGE_HIDE', {
      currentIndex: this.data.currentIndex,
      feedCount: (this.data.feed || []).length,
      videoCurrentSeconds: this.data.videoCurrentSeconds,
      videoPaused: !!this.data.videoPaused
    })
    this.clearWatchTimer()
  },

  onUnload() {
    readRecovery.stop(this)
    this.pageActive = false
    this.homeHidden = false
    this.suppressNextHomeTabRefreshUntil = 0
    this.loadRequestId = (this.loadRequestId || 0) + 1
    this.transitionSourceIndex = -1
    this.pendingSeek = null
    this.progressDragging = false
    this.clearPosterPrefetchRequests()
    this.logUserAction('PAGE_UNLOAD', {
      currentIndex: this.data.currentIndex,
      feedCount: (this.data.feed || []).length
    })
    this.clearWatchTimer()
    this.pauseAllVideos()
  },

  logUserAction(action, detail) {
    debugLog.info('HOME_ACTION', action, Object.assign({
      currentIndex: this.data.currentIndex,
      currentVideoId: this.currentVideoId()
    }, detail || {}))
  },

  currentVideoId() {
    const item = (this.data.feed || [])[this.data.currentIndex] || {}
    return item.videoId || item.id || ''
  },

  playVideoAfterSeek(index, reason) {
    if (index !== this.data.currentIndex || !this.pageActive) return
    const item = (this.data.feed || [])[index] || {}
    const ctx = this.videoContextFor(index)
    if (!ctx) return
    const delayMs = Math.max(0, numberOrDefault(config.VIDEO_SEEK_PLAY_DELAY_MS, 120))
    const generation = ctx._generation
    setTimeout(() => {
      if (index !== this.data.currentIndex || !this.pageActive || this.pendingSeek || ctx._generation !== generation || (this.data.feed[index] || {}).videoId !== item.videoId) return
      ctx.play()
      this.setData({ videoPaused: false })
      debugLog.info('HOME', 'VIDEO_SEEK_PLAY', {
        index,
        videoId: item.videoId || '',
        reason
      })
    }, delayMs)
  },

  feedBatchSize() {
    return Math.max(1, this.metadataAheadCount() + 1)
  },

  loadMoreBatchSize() {
    return Math.max(1, this.metadataAheadCount())
  },

  videoContextFor(index) {
    try { return this.selectComponent(`#feedPlayer${index}`) } catch (error) { return null }
  },

  serverFeedMode(tab) {
    if (tab === '精选') return 'featured'
    if (tab === '关注') return 'following'
    if (tab === '好友') return 'friends'
    return ''
  },

  metadataAheadCount() {
    return Math.max(0, Number(config.VIDEO_FEED_METADATA_AHEAD_COUNT || 0))
  },

  firstFrameSideCount() {
    const budget = Math.max(0, Number(config.VIDEO_FEED_FIRST_FRAME_SIDE_COUNT) || 0)
    const serverCount = Number(this.posterPrefetchCount)
    return isFinite(serverCount) && serverCount >= 0 ? Math.min(budget, serverCount) : budget
  },

  loadedVideoIds() {
    return (this.data.feed || []).map((item) => normalizeVideoId(item.videoId || item.id || '')).filter((id) => !!id)
  },

  loadData() {
    if (!api.token()) {
      this.setData({ error: '', loading: false, feed: [] })
      wx.reLaunch({ url: '/pages/auth/login/login' })
      return
    }
    if (this.data.loading) {
      debugLog.info('HOME', 'LOAD_SKIP_LOADING', {
        currentIndex: this.data.currentIndex,
        feedCount: (this.data.feed || []).length
      })
      return
    }
    this.loadRequestId = (this.loadRequestId || 0) + 1
    this.transitionSourceIndex = -1
    this.clearPosterPrefetchRequests()
    const requestId = this.loadRequestId
    const isStale = () => requestId !== this.loadRequestId || this.pageActive === false
    this.setData({ error: '', loading: true })
    debugLog.info('HOME', 'FEED_LOAD_START', {
      requestId,
      count: this.feedBatchSize(),
      activeTab: this.data.activeTab
    })
    api.getFeed({ isStale, count: this.feedBatchSize(), mode: this.serverFeedMode(this.data.activeTab), purpose: 'feed_initial' })
      .then((res) => {
        if (!res.ok) throw new Error(res.message || '加载失败')
        if (isStale()) return
        if (!Array.isArray(res.feed)) throw new Error('视频列表返回异常，请重试')
        if (res.posterPrefetchCount !== undefined) this.posterPrefetchCount = Number(res.posterPrefetchCount)
        this.feedAccount = res.account || {}
        this.setData({
          tabs: res.tabs || this.data.tabs,
          feed: this.normalizeFeed((res.feed || []).slice(0, 6), 'init'),
          currentIndex: 0,
          loading: false,
          videoPaused: false,
          videoDurationSeconds: 0,
          videoCurrentSeconds: 0,
          videoProgressValue: 0,
          videoProgressPercent: 0,
          showProgressHint: false,
          progressHintText: '',
          posterPreloadList: []
        }, () => {
          this.prefetchPosterImages(0)
          this.activateCurrentVideoSource(0, () => {
            this.syncVideoPlayback()
            this.scheduleMarkCurrentWatched()
            this.ensureFeedAhead(0)
          })
        })
        debugLog.info('HOME', 'FEED_LOAD_OK', {
          requestId,
          feedCount: (res.feed || []).length,
          resetSeen: !!res.resetSeen
        })
      })
      .catch((err) => {
        if (api.isStaleError(err) || isStale()) return
        this.setData({
          error: err && err.message ? err.message : '视频列表暂时无法加载，请重试',
          loading: false
        })
        debugLog.warn('HOME', 'FEED_LOAD_FAIL', {
          requestId,
          error: err && err.message ? err.message : String(err)
        })
      })
  },

  loadMoreFeed(options) {
    if (this.data.loadingMore || this.data.loading || !this.pageActive) return
    const safeOptions = options || {}
    const foreground = safeOptions.foreground === true
    this.setData({ loadingMore: true })
    const requestId = this.loadRequestId
    const isStale = () => requestId !== this.loadRequestId || this.pageActive === false
    const excludeIds = this.loadedVideoIds()
    const current = (this.data.feed || [])[this.data.currentIndex] || {}
    debugLog.info('HOME', 'FEED_MORE_START', {
      foreground,
      count: this.loadMoreBatchSize(),
      excludeCount: excludeIds.length,
      currentIndex: this.data.currentIndex,
      currentVideoId: normalizeVideoId(current.videoId || current.id || '')
    })
    api.getFeed({
      isStale,
      count: this.loadMoreBatchSize(),
      mode: this.serverFeedMode(this.data.activeTab),
      excludeIds,
      currentVideoId: normalizeVideoId(current.videoId || current.id || ''),
      purpose: foreground ? 'feed_next' : 'background_prefetch',
      maxAttempts: foreground ? 3 : 1,
      silentFailure: !foreground
    })
      .then((res) => {
        if (!res.ok) throw new Error(res.message || '加载失败')
        if (isStale()) return
        if (res.posterPrefetchCount !== undefined) this.posterPrefetchCount = Number(res.posterPrefetchCount)
        this.feedAccount = res.account || this.feedAccount || {}
        const nextFeed = this.normalizeFeed((res.feed || []).slice(0, 6), `more_${Date.now()}`)
        const window = feedWindow.append(this.data.feed || [], nextFeed, this.data.currentIndex,
          config.VIDEO_FEED_MAX_ITEMS, config.VIDEO_FEED_HISTORY_ITEMS, this.progressDragging)
        this.prepareFeedRebase(window)
        this.setData({
          feed: window.feed,
          currentIndex: window.currentIndex,
          loadingMore: false
        }, () => {
          this.prefetchPosterImages(this.data.currentIndex)
          this.activateCurrentVideoSource(this.data.currentIndex, () => this.syncVideoPlayback())
        })
        debugLog.info('HOME', 'FEED_MORE_OK', {
          currentCount: this.data.feed.length,
          appendCount: nextFeed.length,
          resetSeen: !!res.resetSeen
        })
      })
      .catch((err) => {
        if (api.isStaleError(err) || isStale()) return
        this.setData({ loadingMore: false })
        const detail = {
          foreground,
          error: err && err.message ? err.message : String(err)
        }
        if (foreground) debugLog.warn('HOME', 'FEED_MORE_FAIL', detail)
        else debugLog.info('HOME', 'FEED_MORE_BACKGROUND_FAIL', detail)
      })
  },

  async refreshCurrentInteractions() {
    const item = this.data.feed[this.data.currentIndex]
    if (!item || !item.videoId) return
    const requestId = this.interactionRequestId = (this.interactionRequestId || 0) + 1
    const isStale = () => this.pageActive === false || requestId !== this.interactionRequestId
    try {
      const result = await api.getVideoDetail(item.videoId, { isStale })
      if (result.ok && !isStale()) this.updateFeedByVideoId(item.videoId, () => presentation.interactionPatch(result.item))
    } catch (error) { if (!isStale()) debugLog.warn('HOME', 'INTERACTIONS_REFRESH_FAIL', { videoId: item.videoId, error: error.message }) }
  },

  prepareFeedRebase(window) {
    if (!window.dropped) return
    this.swiperRebaseIndex = window.currentIndex
    this.transitionSourceIndex = -1
    this.clearPosterPrefetchRequests()
    this.lastWaitingLogByKey = {}
    if (this.pendingSeek) this.pendingSeek.index -= window.dropped
  },

  compactFeed() {
    if (this.progressDragging || !this.pageActive) return
    const window = feedWindow.append(this.data.feed || [], [], this.data.currentIndex,
      config.VIDEO_FEED_MAX_ITEMS, config.VIDEO_FEED_HISTORY_ITEMS)
    if (!window.dropped) return
    this.prepareFeedRebase(window)
    this.setData({ feed: window.feed, currentIndex: window.currentIndex }, () => this.prefetchPosterImages(this.data.currentIndex))
  },

  onMemoryPressure() {
    this.clearPosterPrefetchRequests()
    this.compactFeed()
  },

  normalizeFeed(feed, batchKey) {
    return feed.map((item, index) => {
      const metadata = presentation.fromServer(item)
      const recipeIds = Array.isArray(item.recipeIds) ? item.recipeIds.filter((id) => !!id) : []
      const primaryRecipeId = recipeIds.length ? recipeIds[0] : ''
      const priceCoins = Number(item.priceCoins || 0)
      const priceAmount = Number(item.priceAmount || priceCoins || 0)
      const priceType = item.priceType || (priceCoins > 0 ? 'coin' : 'free')
      const owned = !!item.owned
      let priceText = '免费'
      if (priceType === 'yuanbao' && priceAmount > 0) priceText = `${priceAmount}元宝`
      else if (priceType === 'coin' && priceAmount > 0) priceText = `${priceAmount}金币`
      const videoId = normalizeVideoId(item.videoId || item.id || '')
      const rawVideoUrl = item.videoUrl || ''
      const posterUrl = item.posterUrl || ''
      const account = this.feedAccount || {}
      const followingUserIds = Array.isArray(account.followingUserIds) ? account.followingUserIds : []
      const authorUserId = item.authorUserId || ''
      const authorSelf = !!item.authorSelf || (!!account.userId && authorUserId === account.userId)
      const authorFollowing = typeof item.authorFollowing === 'boolean' ? item.authorFollowing : followingUserIds.indexOf(authorUserId) >= 0
      return Object.assign({}, item, {
        feedKey: `${videoId || primaryRecipeId || 'feed'}_${batchKey || 'batch'}_${index}_${Math.floor(Math.random() * 100000)}`,
        id: videoId || item.id || '',
        videoId,
        rawVideoUrl,
        posterUrl,
        posterSrc: '',
        posterLoaded: false,
        posterFailed: false,
        videoUrl: '',
        videoFrameReady: false,
        recipeIds,
        primaryRecipeId,
        priceCoins,
        priceAmount,
        priceType,
        priceText,
        owned,
        authorInitial: metadata.authorInitial,
        authorAvatarUrl: metadata.authorAvatarUrl,
        authorSelf,
        authorFollowing,
        canFollowAuthor: !!authorUserId && !authorSelf && !authorFollowing,
        followConfirmVisible: false,
        favorite: !!item.favorite,
        liked: !!item.liked,
        actionText: !primaryRecipeId ? '暂无菜谱' : '查看菜谱',
        menuText: item.inMenu ? '已加入菜单' : '加入菜单',
        canAddToMenu: recipeIds.length > 0,
        watchMarked: false
      })
    })
  },

  switchTab(e) {
    const nextTab = e.currentTarget.dataset.tab
    this.logUserAction('SWITCH_TAB', {
      fromTab: this.data.activeTab,
      toTab: nextTab
    })
    this.transitionSourceIndex = -1
    this.setData({
      activeTab: nextTab,
      currentIndex: 0
    }, () => this.loadData())
  },

  onSwiperChange(e) {
    const currentIndex = e.detail.current
    if (!Number.isInteger(currentIndex) || currentIndex < 0 || currentIndex >= this.data.feed.length) return
    if (this.swiperRebaseIndex !== undefined && e.detail.source !== 'touch' && currentIndex !== this.data.currentIndex) return
    if (e.detail.source === 'touch') this.swiperRebaseIndex = undefined
    const fromIndex = this.data.currentIndex
    // A repeated native swiper notification is not a source change. Preserve
    // the known duration and an in-flight seek for the same video.
    if (currentIndex === fromIndex) return
    this.resumeVideo = null
    const feed = this.data.feed || []
    const item = feed[currentIndex] || {}
    this.logUserAction('SWIPER_CHANGE', {
      fromIndex,
      toIndex: currentIndex,
      toVideoId: item.videoId || item.id || '',
      feedCount: feed.length
    })
    this.pendingSeek = null
    this.progressDragging = false
    this.transitionSourceIndex = -1
    this.setData({
      currentIndex,
      videoPaused: false,
      videoDurationSeconds: 0,
      videoCurrentSeconds: 0,
      videoProgressValue: 0,
      videoProgressPercent: 0,
      showProgressHint: false,
      progressHintText: ''
    }, () => {
      this.prefetchPosterImages(currentIndex)
      this.activateCurrentVideoSource(currentIndex, () => {
        this.syncVideoPlayback()
        this.scheduleMarkCurrentWatched()
        this.ensureFeedAhead(currentIndex)
      })
    })
  },

  onSwiperTransition(e) {
    const detail = e.detail || {}
    const dy = Number(detail.dy || 0)
    const dx = Number(detail.dx || 0)
    if (Math.max(Math.abs(dy), Math.abs(dx)) < 16) return
    this.swiperRebaseIndex = undefined
    const currentIndex = this.data.currentIndex
    if (this.transitionSourceIndex === currentIndex) return
    const feed = this.data.feed || []
    const extraIndexes = []
    if (Math.abs(dy) >= Math.abs(dx) && dy !== 0) {
      const targetIndex = dy < 0 ? currentIndex + 1 : currentIndex - 1
      if (targetIndex >= 0 && targetIndex < feed.length) extraIndexes.push(targetIndex)
    } else {
      if (currentIndex > 0) extraIndexes.push(currentIndex - 1)
      if (currentIndex + 1 < feed.length) extraIndexes.push(currentIndex + 1)
    }
    if (!extraIndexes.length) return
    this.transitionSourceIndex = currentIndex
    this.logUserAction('SWIPER_TRANSITION', {
      currentIndex,
      dy,
      dx,
      targetIndexes: extraIndexes
    })
    this.prefetchPosterImages(currentIndex)
    this.ensureFeedAhead(currentIndex)
  },

  onSwiperAnimationFinish(e) {
    const detail = e.detail || {}
    const eventIndex = Number(detail.current)
    if (this.swiperRebaseIndex !== undefined && eventIndex !== this.data.currentIndex) return
    const feed = this.data.feed || []
    const currentIndex = !isNaN(eventIndex) && eventIndex >= 0 && eventIndex < feed.length ? eventIndex : this.data.currentIndex
    this.logUserAction('SWIPER_ANIMATION_FINISH', {
      eventIndex,
      finalIndex: currentIndex,
      feedCount: feed.length
    })
    this.transitionSourceIndex = -1
    if (currentIndex !== this.data.currentIndex) {
      this.setData({
        currentIndex,
        videoPaused: false,
        videoDurationSeconds: 0,
        videoCurrentSeconds: 0,
        videoProgressValue: 0,
        videoProgressPercent: 0,
        showProgressHint: false,
        progressHintText: ''
      }, () => {
        this.prefetchPosterImages(currentIndex)
        this.activateCurrentVideoSource(currentIndex, () => {
          this.syncVideoPlayback()
          this.scheduleMarkCurrentWatched()
          this.ensureFeedAhead(currentIndex)
        })
      })
      return
    }
    this.prefetchPosterImages(currentIndex)
    this.activateCurrentVideoSource(currentIndex, () => {
      this.syncVideoPlayback()
      this.compactFeed()
    })
  },

  onVideoPlay(e) {
    const index = Number(e.currentTarget.dataset.index)
    if (index === this.data.currentIndex) {
      const item = this.data.feed[index] || {}
      if (this.data.videoPaused) this.setData({ videoPaused: false })
      debugLog.info('HOME', 'VIDEO_PLAY', {
        index,
        videoId: item.videoId || ''
      })
      this.scheduleMarkCurrentWatched()
    }
  },

  onVideoPause(e) {
    const index = Number(e.currentTarget.dataset.index)
    if (index === this.data.currentIndex && this.pageActive) {
      if (this.data.videoPaused) return
      const item = this.data.feed[index] || {}
      this.setData({ videoPaused: true })
      debugLog.info('HOME', 'VIDEO_PAUSE', {
        index,
        videoId: item.videoId || ''
      })
    }
  },

  onVideoTap(e) {
    const index = Number(e.currentTarget.dataset.index)
    if (index !== this.data.currentIndex) return
    const now = Date.now()
    if (this.ignoreVideoTapUntil && now < this.ignoreVideoTapUntil) {
      this.logUserAction('VIDEO_TAP_IGNORED_AFTER_PROGRESS', {
        index,
        ignoreLeftMilliseconds: this.ignoreVideoTapUntil - now
      })
      return
    }
    const ctx = this.videoContextFor(index)
    if (!ctx) return
    const item = this.data.feed[index] || {}
    this.logUserAction('VIDEO_TAP', {
      index,
      videoId: item.videoId || '',
      nextPaused: !this.data.videoPaused
    })
    if (this.data.videoPaused) {
      ctx.play()
      this.setData({ videoPaused: false })
    } else {
      ctx.pause()
      this.setData({ videoPaused: true })
    }
  },

  onVideoTimeUpdate(e) {
    const index = Number(e.currentTarget.dataset.index)
    if (index !== this.data.currentIndex) return
    const detail = e.detail || {}
    const duration = Number(detail.duration || this.data.videoDurationSeconds || 0)
    const currentTime = Number(detail.currentTime || 0)
    if (!this.progressDragging) this.tryMarkCurrentVideoWatched(index, currentTime)
    if (this.progressDragging) return
    const progressValue = duration > 0 ? Math.max(0, Math.min(1000, Math.round(currentTime * 1000 / duration))) : 0
    const now = Date.now()
    const intervalMs = Math.max(100, numberOrDefault(config.VIDEO_PROGRESS_UPDATE_INTERVAL_MS, 500))
    if (this.lastProgressUiUpdateMs && now - this.lastProgressUiUpdateMs < intervalMs && progressValue !== 0) return
    this.lastProgressUiUpdateMs = now
    this.setData({
      videoDurationSeconds: duration,
      videoCurrentSeconds: currentTime,
      videoProgressValue: progressValue,
      videoProgressPercent: progressPercentFromValue(progressValue)
    })
  },

  readProgressTouchPosition(e, callback) {
    const touches = e.touches && e.touches.length ? e.touches : (e.changedTouches || [])
    const touch = touches && touches.length ? touches[0] : null
    if (!touch) return
    const clientX = Number(touch.clientX || 0)
    const handleRect = (rect) => {
      if (!rect || !rect.width) return
      callback(clientX, rect)
    }
    if (this.progressTouchRect && this.progressTouchRect.width) {
      handleRect(this.progressTouchRect)
      return
    }
    wx.createSelectorQuery()
      .in(this)
      .select('.progress-track')
      .boundingClientRect((rect) => {
        this.progressTouchRect = rect
        handleRect(rect)
      })
      .exec()
  },

  progressValueFromTouchDrag(clientX, rect) {
    const startValue = this.progressDragStartValue === undefined ? this.data.videoProgressValue : this.progressDragStartValue
    const startX = this.progressDragStartX === undefined ? clientX : this.progressDragStartX
    const width = rect && rect.width ? rect.width : 1
    return clampProgressValue(startValue + (clientX - startX) * 1000 / width)
  },

  updateProgressDragValue(index, value, source) {
    const seekSeconds = secondsFromProgress(this.data.videoDurationSeconds, value)
    this.setData({
      videoProgressValue: value,
      videoProgressPercent: progressPercentFromValue(value),
      videoCurrentSeconds: seekSeconds,
      showProgressHint: true,
      progressHintText: formatProgressHint(seekSeconds, this.data.videoDurationSeconds)
    })
    debugLog.info('HOME', 'VIDEO_PROGRESS_DRAG_VALUE', {
      index,
      value,
      seekSeconds,
      source
    })
  },

  finishProgressSeek(index, value, source) {
    const duration = Number(this.data.videoDurationSeconds || 0)
    const now = Date.now()
    this.progressDragging = false
    this.progressDragStartX = undefined
    this.progressDragStartValue = undefined
    this.progressDragLastValue = undefined
    this.progressDragMoved = false
    this.ignoreVideoTapUntil = now + Math.max(0, numberOrDefault(config.VIDEO_PROGRESS_TAP_IGNORE_MS, 500))
    this.lastProgressUiUpdateMs = now
    this.setData({
      videoProgressValue: value,
      videoProgressPercent: progressPercentFromValue(value),
      showProgressHint: false,
      progressHintText: ''
    })
    if (index !== this.data.currentIndex || duration <= 0) {
      this.logUserAction('PROGRESS_DRAG_END_IGNORED', {
        index,
        value,
        durationSeconds: duration,
        currentIndex: this.data.currentIndex,
        source
      })
      return
    }
    const seekSeconds = secondsFromProgress(duration, value)
    const ctx = this.videoContextFor(index)
    const item = this.data.feed[index] || {}
    const token = `${now}_${Math.floor(Math.random() * 100000)}`
    this.pendingSeek = {
      token,
      index,
      videoId: item.videoId || '',
      seekSeconds,
      startMilliseconds: now
    }
    this.logUserAction('PROGRESS_DRAG_END', {
      index,
      videoId: item.videoId || '',
      value,
      seekSeconds,
      durationSeconds: duration,
      dragMilliseconds: this.progressDragStartMs ? now - this.progressDragStartMs : 0,
      source
    })
    if (ctx) {
      ctx.seek(seekSeconds)
      this.pendingSeek.generation = ctx._generation
    } else {
      this.pendingSeek = null
      debugLog.warn('HOME', 'VIDEO_SEEK_CONTEXT_MISSING', {
        index,
        videoId: item.videoId || '',
        seekSeconds
      })
    }
    this.setData({
      videoPaused: false,
      videoCurrentSeconds: seekSeconds
    })
  },

  onProgressTouchStart(e) {
    const index = Number(e.currentTarget.dataset.index)
    if (!(Number(this.data.videoDurationSeconds) > 0)) {
      this.setData({ showProgressHint: true, progressHintText: '视频信息加载中…' })
      return
    }
    this.progressTouchRect = null
    this.readProgressTouchPosition(e, (clientX, rect) => {
      const now = Date.now()
      const value = clampProgressValue(this.data.videoProgressValue)
      const seekSeconds = secondsFromProgress(this.data.videoDurationSeconds, value)
      this.progressDragging = true
      this.progressDragStartMs = now
      this.lastProgressDragUpdateMs = now
      this.progressDragStartX = clientX
      this.progressDragStartValue = value
      this.progressDragLastValue = value
      this.progressDragMoved = false
      this.progressTouchRect = rect
      this.logUserAction('PROGRESS_DRAG_START', {
        index,
        value,
        seekSeconds,
        durationSeconds: this.data.videoDurationSeconds,
        source: 'touch'
      })
      this.setData({
        showProgressHint: true,
        progressHintText: formatProgressHint(seekSeconds, this.data.videoDurationSeconds)
      })
    })
  },

  onProgressTouchMove(e) {
    const index = Number(e.currentTarget.dataset.index)
    if (!this.progressDragging) return
    const now = Date.now()
    const intervalMs = Math.max(50, numberOrDefault(config.VIDEO_PROGRESS_DRAG_UPDATE_INTERVAL_MS, 120))
    if (this.lastProgressDragUpdateMs && now - this.lastProgressDragUpdateMs < intervalMs) return
    this.readProgressTouchPosition(e, (clientX, rect) => {
      const value = this.progressValueFromTouchDrag(clientX, rect)
      if (Math.abs(clientX - (this.progressDragStartX === undefined ? clientX : this.progressDragStartX)) >= 2) {
        this.progressDragMoved = true
      }
      this.progressDragLastValue = value
      this.lastProgressDragUpdateMs = now
      this.updateProgressDragValue(index, value, 'touch_move')
    })
  },

  onProgressTouchEnd(e) {
    const index = Number(e.currentTarget.dataset.index)
    const finish = (value, moved) => {
      this.progressTouchRect = null
      if (!moved) {
        this.progressDragging = false
        this.progressDragStartX = undefined
        this.progressDragStartValue = undefined
        this.progressDragLastValue = undefined
        this.progressDragMoved = false
        this.setData({ showProgressHint: false, progressHintText: '' })
        this.logUserAction('PROGRESS_DRAG_END_NO_MOVE', { index, value })
        return
      }
      this.finishProgressSeek(index, value, 'touch_end')
    }
    if (!this.progressDragging) {
      finish(clampProgressValue(this.data.videoProgressValue), false)
      return
    }
    this.readProgressTouchPosition(e, (clientX, rect) => {
      const value = this.progressValueFromTouchDrag(clientX, rect)
      const moved = !!this.progressDragMoved ||
        Math.abs(clientX - (this.progressDragStartX === undefined ? clientX : this.progressDragStartX)) >= 2
      this.progressDragLastValue = value
      finish(value, moved)
    })
  },

  onProgressTouchCancel(e) {
    const index = Number(e.currentTarget.dataset.index)
    this.progressDragging = false
    this.progressTouchRect = null
    this.progressDragStartX = undefined
    this.progressDragStartValue = undefined
    this.progressDragLastValue = undefined
    this.progressDragMoved = false
    this.setData({ showProgressHint: false, progressHintText: '' })
    this.logUserAction('PROGRESS_DRAG_CANCEL', { index })
  },

  onProgressChanging(e) {
    if (!(Number(this.data.videoDurationSeconds) > 0)) {
      this.setData({ showProgressHint: true, progressHintText: '视频信息加载中…' })
      return
    }
    const now = Date.now()
    const value = clampProgressValue(e.detail && e.detail.value !== undefined ? e.detail.value : 0)
    const seekSeconds = secondsFromProgress(this.data.videoDurationSeconds, value)
    if (!this.progressDragging) {
      this.progressDragging = true
      this.progressDragStartMs = now
      this.logUserAction('PROGRESS_DRAG_START', {
        index: Number(e.currentTarget.dataset.index),
        value,
        seekSeconds,
        durationSeconds: this.data.videoDurationSeconds
      })
    }
    const intervalMs = Math.max(50, numberOrDefault(config.VIDEO_PROGRESS_DRAG_UPDATE_INTERVAL_MS, 120))
    if (!this.lastProgressDragUpdateMs || now - this.lastProgressDragUpdateMs >= intervalMs) {
      this.lastProgressDragUpdateMs = now
      this.setData({
        videoProgressValue: value,
        videoProgressPercent: progressPercentFromValue(value),
        videoCurrentSeconds: seekSeconds,
        showProgressHint: true,
        progressHintText: formatProgressHint(seekSeconds, this.data.videoDurationSeconds)
      })
    }
  },

  onProgressAreaTap(e) {
    const index = Number(e.currentTarget.dataset.index)
    this.ignoreVideoTapUntil = Date.now() + Math.max(0, numberOrDefault(config.VIDEO_PROGRESS_TAP_IGNORE_MS, 500))
    this.logUserAction('PROGRESS_AREA_TAP', {
      index,
      ignoreMilliseconds: Math.max(0, numberOrDefault(config.VIDEO_PROGRESS_TAP_IGNORE_MS, 500))
    })
  },

  onProgressChange(e) {
    const index = Number(e.currentTarget.dataset.index)
    const value = clampProgressValue(e.detail && e.detail.value !== undefined ? e.detail.value : 0)
    this.finishProgressSeek(index, value, 'slider')
  },

  onVideoLoadedMetadata(e) {
    const index = Number(e.currentTarget.dataset.index)
    const item = this.data.feed[index] || {}
    if (index === this.data.currentIndex) {
      const duration = e.detail && e.detail.duration ? Number(e.detail.duration) : 0
      if (duration > 0) this.setData({ videoDurationSeconds: duration })
      if (this.resumeVideo && this.resumeVideo.key === item.feedKey && this.resumeVideo.position > 0) {
        const position = this.resumeVideo.position
        this.resumeVideo = null
        const player = this.videoContextFor(index)
        if (player) { player.seek(position); if (this.data.videoPaused) player.pause() }
      }
      this.prefetchPosterImages(index)
    }
    debugLog.info('HOME', 'VIDEO_METADATA', {
      index,
      videoId: item.videoId || '',
      width: e.detail && e.detail.width ? e.detail.width : 0,
      height: e.detail && e.detail.height ? e.detail.height : 0,
      duration: e.detail && e.detail.duration ? e.detail.duration : 0
    })
  },

  onVideoCanPlay(e) {
    const index = Number(e.currentTarget.dataset.index)
    const item = this.data.feed[index] || {}
    debugLog.info('HOME', 'VIDEO_CAN_PLAY', {
      index,
      videoId: item.videoId || ''
    })
    if (index === this.data.currentIndex) {
      this.prefetchPosterImages(index)
    }
  },

  onVideoWaiting(e) {
    const index = Number(e.currentTarget.dataset.index)
    const item = this.data.feed[index] || {}
    const key = `${index}:${item.videoId || ''}`
    const now = Date.now()
    const intervalMs = Math.max(1000, numberOrDefault(config.VIDEO_WAITING_LOG_INTERVAL_MS, 5000))
    if (this.lastWaitingLogByKey && this.lastWaitingLogByKey[key] && now - this.lastWaitingLogByKey[key] < intervalMs) return
    this.lastWaitingLogByKey = this.lastWaitingLogByKey || {}
    this.lastWaitingLogByKey[key] = now
    debugLog.info('HOME', 'VIDEO_WAITING', {
      index,
      videoId: item.videoId || '',
      pendingSeek: !!this.pendingSeek
    })
  },

  onVideoSeekComplete(e) {
    const index = Number(e.currentTarget.dataset.index)
    const item = this.data.feed[index] || {}
    const position = e.detail && e.detail.position !== undefined ? Number(e.detail.position) : 0
    const pendingSeek = this.pendingSeek
    const matchedPendingSeek = !!(pendingSeek && pendingSeek.index === index && pendingSeek.videoId === item.videoId &&
      e.detail && e.detail.generation === pendingSeek.generation && Math.abs(Number(e.detail.requestedPosition) - pendingSeek.seekSeconds) < 0.001)
    debugLog.info('HOME', 'VIDEO_SEEK_COMPLETE', {
      index,
      videoId: item.videoId || '',
      position,
      matchedPendingSeek,
      pendingSeekSeconds: pendingSeek ? pendingSeek.seekSeconds : 0,
      waitMilliseconds: pendingSeek ? Date.now() - pendingSeek.startMilliseconds : 0
    })
    if (matchedPendingSeek) {
      this.pendingSeek = null
      if (e.detail.playing !== false && this.data.videoPaused) this.setData({ videoPaused: false })
    }
  },

  onVideoFrame(e) {
    const index = Number(e.currentTarget.dataset.index)
    if (index === this.data.currentIndex) this.markVideoFrameReady(index,
      e.detail && ['http-native', 'local-segments'].includes(e.detail.backend) ? 'native_timeupdate' :
        e.detail && e.detail.backend === 'local-preview' ? 'local_preview' : 'canvas_frame')
  },

  onVideoEnded(e) {
    const index = Number(e.currentTarget.dataset.index)
    if (index !== this.data.currentIndex) return
    this.setData({
      videoCurrentSeconds: 0,
      videoProgressValue: 0,
      videoProgressPercent: 0
    })
  },

  onPosterLoad(e) {
    const index = Number(e.currentTarget.dataset.index)
    const item = this.data.feed[index] || {}
    debugLog.info('HOME', 'VIDEO_POSTER_LOAD_OK', {
      index,
      videoId: item.videoId || ''
    })
  },

  onPosterError(e) {
    const index = Number(e.currentTarget.dataset.index)
    const item = this.data.feed[index] || {}
    if (!item) return
    const updates = {}
    updates[`feed[${index}].posterSrc`] = ''
    updates[`feed[${index}].posterLoaded`] = false
    updates[`feed[${index}].posterFailed`] = true
    this.setData(updates)
    this.posterFailCount = (this.posterFailCount || 0) + 1
    debugLog.warn('HOME', 'VIDEO_POSTER_LOAD_FAIL', {
      index,
      videoId: item.videoId || '',
      posterUrl: item.posterUrl || '',
      errMsg: e && e.detail && e.detail.errMsg ? e.detail.errMsg : '',
      posterFailCount: this.posterFailCount
    })
    const disableAfter = Math.max(1, numberOrDefault(config.VIDEO_POSTER_DISABLE_AFTER_FAIL_COUNT, 1))
    if (this.posterFailCount >= disableAfter) {
      this.posterPrefetchDisabledByFail = true
      debugLog.warn('HOME', 'VIDEO_POSTER_PREFETCH_DISABLED', {
        posterFailCount: this.posterFailCount,
        disableAfter
      })
    }
  },

  onPosterPreloadLoad(e) {
    const dataset = e.currentTarget.dataset || {}
    debugLog.info('HOME', 'VIDEO_POSTER_PRELOAD_IMAGE_OK', {
      index: Number(dataset.index),
      videoId: dataset.videoId || ''
    })
  },

  onPosterPreloadError(e) {
    const dataset = e.currentTarget.dataset || {}
    debugLog.warn('HOME', 'VIDEO_POSTER_PRELOAD_IMAGE_FAIL', {
      index: Number(dataset.index),
      videoId: dataset.videoId || '',
      errMsg: e && e.detail && e.detail.errMsg ? e.detail.errMsg : ''
    })
  },

  onVideoError(e) {
    const index = Number(e.currentTarget.dataset.index)
    const item = this.data.feed[index] || {}
    if (index === this.data.currentIndex) { this.clearWatchTimer(); this.pendingSeek = null }
    debugLog.warn('HOME', 'VIDEO_ERROR', {
      index,
      videoId: item.videoId || '',
      errMsg: e && e.detail ? (e.detail.message || e.detail.errMsg || '') : ''
    })
    wx.showToast({ title: '视频加载失败', icon: 'none' })
  },

  ensureFeedAhead(currentIndex) {
    const prefetchCount = Math.max(0, Number(config.VIDEO_FEED_PREFETCH_COUNT || 0))
    const metadataAheadCount = this.metadataAheadCount()
    const feed = this.data.feed || []
    const aheadCount = Math.max(0, feed.length - currentIndex - 1)
    const threshold = prefetchCount > 0 ? Math.max(prefetchCount, metadataAheadCount) : metadataAheadCount
    if (aheadCount >= threshold) return
    if (threshold > 0 || currentIndex >= feed.length - 1) {
      this.loadMoreFeed({ foreground: currentIndex >= feed.length - 1 })
    }
  },

  activateCurrentVideoSource(currentIndex, callback) {
    return this.activateVideoSources(currentIndex, [], callback)
  },

  firstFrameIndexes(currentIndex) {
    const feed = this.data.feed || []
    const sideCount = this.firstFrameSideCount()
    const indexes = []
    if (currentIndex >= 0 && currentIndex < feed.length) indexes.push(currentIndex)
    for (let offset = 1; offset <= sideCount; offset += 1) {
      const nextIndex = currentIndex + offset
      if (nextIndex < feed.length) indexes.push(nextIndex)
    }
    return indexes
  },

  clearPosterPrefetchRequests() {
    this.posterPrefetchQueue = []
    ;(this.posterPrefetchTasks || []).forEach((task) => {
      if (task && typeof task.abort === 'function') {
        try {
          task.abort()
        } catch (err) {
          debugLog.warn('HOME', 'VIDEO_POSTER_PREFETCH_ABORT_FAIL', {
            error: err && err.message ? err.message : String(err)
          })
        }
      }
    })
    this.posterPrefetchTasks = []
    this.posterPrefetchRunning = 0
    this.posterPrefetchRequestedByVideoId = {}
    this.posterPreloadSignature = ''
  },

  enqueuePosterPrefetchRequests(indexes) {
    if (config.VIDEO_POSTER_PREFETCH_REQUEST_ENABLED !== true) return
    const feed = this.data.feed || []
    this.posterPrefetchRequestedByVideoId = this.posterPrefetchRequestedByVideoId || {}
    this.posterPrefetchQueue = this.posterPrefetchQueue || []
    ;(indexes || []).forEach((index) => {
      const item = feed[index] || {}
      const videoId = item.videoId || item.id || ''
      if (!videoId || !item.posterUrl || item.posterFailed || this.posterPrefetchRequestedByVideoId[videoId]) return
      this.posterPrefetchRequestedByVideoId[videoId] = true
      this.posterPrefetchQueue.push({
        index,
        videoId,
        feedKey: item.feedKey || '',
        posterUrl: item.posterUrl,
        loadRequestId: this.loadRequestId || 0
      })
    })
    this.pumpPosterPrefetchQueue()
  },

  pumpPosterPrefetchQueue() {
    const maxConcurrency = Math.max(1, Number(config.VIDEO_POSTER_PREFETCH_CONCURRENCY || 2))
    this.posterPrefetchQueue = this.posterPrefetchQueue || []
    this.posterPrefetchTasks = this.posterPrefetchTasks || []
    this.posterPrefetchRunning = this.posterPrefetchRunning || 0
    while (this.posterPrefetchRunning < maxConcurrency && this.posterPrefetchQueue.length) {
      const taskInfo = this.posterPrefetchQueue.shift()
      if (!taskInfo || taskInfo.loadRequestId !== (this.loadRequestId || 0)) continue
      this.posterPrefetchRunning += 1
      debugLog.info('HOME', 'VIDEO_POSTER_PREFETCH_START', {
        index: taskInfo.index,
        videoId: taskInfo.videoId,
        running: this.posterPrefetchRunning,
        queued: this.posterPrefetchQueue.length
      })
      const prefetchTransport = config.NETWORK_TRANSPORT === 'gateway' ? require('../../utils/gatewayMediaCache').prefetch : wx.request
      const requestTask = prefetchTransport({
        url: taskInfo.posterUrl,
        method: 'GET',
        responseType: 'arraybuffer',
        timeout: Math.max(1000, Number(config.VIDEO_POSTER_PREFETCH_TIMEOUT_MS || 10000)),
        success: (res) => {
          const body = res && res.data ? res.data : null
          debugLog.info('HOME', 'VIDEO_POSTER_PREFETCH_OK', {
            index: taskInfo.index,
            videoId: taskInfo.videoId,
            statusCode: res ? res.statusCode : 0,
            bytes: body && body.byteLength ? body.byteLength : 0
          })
        },
        fail: (err) => {
          debugLog.warn('HOME', 'VIDEO_POSTER_PREFETCH_FAIL', {
            index: taskInfo.index,
            videoId: taskInfo.videoId,
            errMsg: err && err.errMsg ? err.errMsg : String(err)
          })
        },
        complete: () => {
          this.posterPrefetchRunning = Math.max(0, (this.posterPrefetchRunning || 1) - 1)
          this.posterPrefetchTasks = (this.posterPrefetchTasks || []).filter((item) => item !== requestTask)
          this.pumpPosterPrefetchQueue()
        }
      })
      this.posterPrefetchTasks.push(requestTask)
    }
  },

  prefetchPosterImages(currentIndex) {
    if (config.VIDEO_POSTER_PREFETCH_ENABLED !== true) return
    if (this.posterPrefetchDisabledByFail) return
    const feed = this.data.feed || []
    const indexes = this.firstFrameIndexes(currentIndex)
    const updates = {}
    let changed = false
    const preloadList = []
    const wanted = new Set(indexes)
    if (currentIndex > 0) wanted.add(currentIndex - 1)
    feed.forEach((item, index) => {
      if (!wanted.has(index) && item.posterSrc) { updates[`feed[${index}].posterSrc`] = ''; changed = true }
    })
    indexes.forEach((index) => {
      const item = feed[index] || {}
      if (!item.posterUrl || item.posterFailed) return
      if (index !== currentIndex) {
        preloadList.push({
          index,
          videoId: item.videoId || item.id || '',
          feedKey: item.feedKey || '',
          posterUrl: item.posterUrl
        })
      }
      if (item.posterLoaded || item.posterSrc === item.posterUrl) return
      updates[`feed[${index}].posterSrc`] = item.posterUrl
      updates[`feed[${index}].posterLoaded`] = true
      changed = true
    })
    const preloadSignature = preloadList.map((item) => `${item.feedKey}:${item.posterUrl}`).join('|')
    if (config.VIDEO_POSTER_IMAGE_PRELOAD_ENABLED !== false && preloadSignature !== this.posterPreloadSignature) {
      this.posterPreloadSignature = preloadSignature
      updates.posterPreloadList = preloadList
      changed = true
    }
    if (changed) {
      this.setData(updates)
      debugLog.info('HOME', 'VIDEO_POSTER_URL_READY', {
        currentIndex,
        preparedIndexes: indexes,
        preloadCount: preloadList.length
      })
    }
    this.enqueuePosterPrefetchRequests(indexes)
  },

  activateVideoSources(currentIndex, extraIndexes, callback) {
    const feed = this.data.feed || []
    const activeIndexes = {}
    activeIndexes[currentIndex] = true
    ;(extraIndexes || []).forEach((index) => {
      if (index >= 0 && index < feed.length) activeIndexes[index] = true
    })
    const updates = {}
    let changed = false
    for (let i = 0; i < feed.length; i += 1) {
      const targetUrl = activeIndexes[i] ? (feed[i].rawVideoUrl || '') : ''
      if ((feed[i].videoUrl || '') !== targetUrl) {
        if (!targetUrl && feed[i].videoUrl) {
          const previous = this.videoContextFor(i)
          if (previous && previous.release) previous.release()
        }
        updates[`feed[${i}].videoUrl`] = targetUrl
        if (targetUrl) updates[`feed[${i}].videoFrameReady`] = false
        changed = true
      }
    }
    if (!changed) {
      if (callback) callback()
      return
    }
    this.setData(updates, () => {
      const item = (this.data.feed || [])[currentIndex] || {}
      debugLog.info('HOME', 'VIDEO_SOURCE_ACTIVE', {
        currentIndex,
        videoId: item.videoId || '',
        hasVideoUrl: !!item.videoUrl,
        extraIndexes: extraIndexes || [],
        disabledVideoSources: Math.max(0, feed.length - Object.keys(activeIndexes).length)
      })
      if (callback) callback()
    })
  },

  markVideoFrameReady(index, reason) {
    const item = (this.data.feed || [])[index] || {}
    if (!item.videoUrl || item.videoFrameReady) return
    const updates = {}
    updates[`feed[${index}].videoFrameReady`] = true
    this.setData(updates)
    debugLog.info('HOME', 'VIDEO_FRAME_READY', {
      index,
      videoId: item.videoId || '',
      reason
    })
  },

  syncVideoPlayback(options) {
    const safeOptions = options || {}
    const feed = this.data.feed || []
    for (let i = 0; i < feed.length; i += 1) {
      const ctx = this.videoContextFor(i)
      if (!ctx) continue
      if (i === this.data.currentIndex && this.pageActive) {
        if (safeOptions.restorePosition && this.data.videoCurrentSeconds > 0) {
          ctx.seek(this.data.videoCurrentSeconds)
          debugLog.info('HOME', 'VIDEO_RESTORE_POSITION', {
            index: i,
            videoId: (feed[i] || {}).videoId || '',
            seconds: this.data.videoCurrentSeconds,
            paused: !!this.data.videoPaused
          })
          if (!this.data.videoPaused) {
            this.playVideoAfterSeek(i, 'restore')
            continue
          }
        }
        if (this.data.videoPaused) ctx.pause()
        else ctx.play()
      } else {
        ctx.pause()
      }
    }
  },

  pauseAllVideos(release = false) {
    const feed = this.data.feed || []
    for (let i = 0; i < feed.length; i += 1) {
      const ctx = this.videoContextFor(i)
      if (ctx) { if (release && ctx.release) ctx.release(); else ctx.pause() }
    }
  },

  pauseVideoIndexes(indexes) {
    ;(indexes || []).forEach((index) => {
      const ctx = this.videoContextFor(index)
      const item = (this.data.feed || [])[index] || {}
      if (ctx) {
        ctx.seek(0)
        ctx.pause()
        debugLog.info('HOME', 'VIDEO_ADJACENT_FIRST_FRAME_PREPARE', {
          index,
          videoId: item.videoId || ''
        })
      }
    })
  },

  clearWatchTimer() {
    if (this.watchTimer) {
      clearTimeout(this.watchTimer)
      this.watchTimer = null
    }
  },

  scheduleMarkCurrentWatched() {
    this.clearWatchTimer()
  },

  tryMarkCurrentVideoWatched(index, currentTimeSeconds) {
    const thresholdSeconds = Math.max(0.5, Number(config.VIDEO_FEED_WATCH_MARK_DELAY_MS || 0) / 1000)
    if (Number(currentTimeSeconds || 0) < thresholdSeconds) return
    const item = (this.data.feed || [])[index] || {}
    if (!this.pageActive || index !== this.data.currentIndex || !item.videoId || item.watchMarked) return
    if (this.isActionRequestPending('watchRequestMap', item.videoId)) return
    this.setActionRequestPending('watchRequestMap', item.videoId, true)
    const feedKey = item.feedKey
    api.markVideoWatched(item.videoId)
      .then((res) => {
        this.setActionRequestPending('watchRequestMap', item.videoId, false)
        if (!res.ok) throw new Error(res.message || '标记失败')
        const feed = this.data.feed.slice()
        const latest = feed[index] || {}
        if (latest.feedKey === feedKey) {
          feed[index] = Object.assign({}, latest, { watchMarked: true })
          this.setData({ feed }, () => this.ensureFeedAhead(this.data.currentIndex))
        } else {
          this.ensureFeedAhead(this.data.currentIndex)
        }
        debugLog.info('HOME', 'VIDEO_WATCH_MARK_OK', {
          videoId: item.videoId,
          currentTimeSeconds,
          watchedAtSeconds: res.watchedAtSeconds || 0
        })
      })
      .catch((err) => {
        this.setActionRequestPending('watchRequestMap', item.videoId, false)
        debugLog.warn('HOME', 'VIDEO_WATCH_MARK_FAIL', {
          videoId: item.videoId,
          currentTimeSeconds,
          error: err && err.message ? err.message : String(err)
        })
      })
  },

  openRecipe(e) {
    const index = Number(e.currentTarget.dataset.index)
    const item = this.data.feed[index] || {}
    const recipeId = item.primaryRecipeId
    this.logUserAction('OPEN_RECIPE', {
      index,
      videoId: item.videoId || '',
      recipeId,
      owned: !!item.owned
    })
    if (!recipeId) {
      wx.showToast({ title: '菜谱不存在', icon: 'none' })
      return
    }
    wx.navigateTo({ url: `/pages/recipe/recipe?id=${recipeId}` })
  },

  openAuthor(event) {
    const item = this.data.feed[Number(event.currentTarget.dataset.index)] || {}
    socialActions.openProfile(item.authorUserId)
  },

  async addToMenu(event) {
    const index = Number(event.currentTarget.dataset.index)
    const item = this.data.feed[index] || {}
    if (!item.primaryRecipeId || item.inMenu || this.menuJoining) return
    this.menuJoining = true
    this.interactionRequestId = (this.interactionRequestId || 0) + 1
    const videoId = item.videoId
    try {
      await menuActions.join(item.primaryRecipeId)
      if (this.pageActive === false) return
      const feed = this.data.feed.map(entry => entry.primaryRecipeId === item.primaryRecipeId ? Object.assign({}, entry, { inMenu: true, menuText: '已加入菜单' }) : entry)
      this.setData({ feed })
      wx.showToast({ title: '已加入菜单', icon: 'success' })
    } catch (err) { if (this.pageActive !== false) wx.showToast({ title: err.message || '加入失败', icon: 'none' }) }
    finally { this.menuJoining = false }
  },

  handleRecipeAction(event) { this.openRecipe(event) },

  isActionRequestPending(storeName, key) {
    if (!key) return false
    const store = this[storeName] || {}
    return !!store[key]
  },

  setActionRequestPending(storeName, key, pending) {
    if (!key) return
    const store = this[storeName] || {}
    if (pending) store[key] = true
    else delete store[key]
    this[storeName] = store
  },

  updateFeedByVideoId(videoId, updater) {
    if (!videoId || typeof updater !== 'function') return []
    const feed = (this.data.feed || []).map((feedItem) => {
      const itemVideoId = feedItem.videoId || feedItem.id || ''
      if (itemVideoId !== videoId) return feedItem
      return Object.assign({}, feedItem, updater(feedItem) || {})
    })
    this.setData({ feed })
    return feed
  },

  followAuthor(e) {
    const index = Number(e.currentTarget.dataset.index)
    const item = this.data.feed[index] || {}
    const authorUserId = item.authorUserId || ''
    this.logUserAction('FOLLOW_AUTHOR_TAP', {
      index,
      videoId: item.videoId || item.id || '',
      authorUserId,
      authorFollowing: !!item.authorFollowing
    })
    if (!authorUserId || item.authorSelf) {
      wx.showToast({ title: '无法关注该作者', icon: 'none' })
      return
    }
    if (this.isActionRequestPending('followRequestMap', authorUserId)) {
      debugLog.info('HOME', 'FOLLOW_AUTHOR_IGNORE_PENDING', { authorUserId })
      return
    }
    this.setActionRequestPending('followRequestMap', authorUserId, true)
    this.interactionRequestId = (this.interactionRequestId || 0) + 1
    api.toggleFollow(authorUserId)
      .then((res) => {
        this.setActionRequestPending('followRequestMap', authorUserId, false)
        if (!res.ok) throw new Error(res.message)
        const following = !!res.following
        this.recordGlobalFollowState(authorUserId, following)
        const feed = (this.data.feed || []).map((feedItem) => {
          if ((feedItem.authorUserId || '') !== authorUserId) return feedItem
          return Object.assign({}, feedItem, {
            authorFollowing: following,
            canFollowAuthor: !following && !feedItem.authorSelf,
            followConfirmVisible: following
          })
        })
        this.setData({ feed })
        if (following) {
          setTimeout(() => {
            const updates = {}
            const currentFeed = this.data.feed || []
            for (let i = 0; i < currentFeed.length; i += 1) {
              if ((currentFeed[i].authorUserId || '') === authorUserId && currentFeed[i].followConfirmVisible) {
                updates[`feed[${i}].followConfirmVisible`] = false
              }
            }
            if (Object.keys(updates).length) this.setData(updates)
          }, 900)
        }
        debugLog.info('HOME', 'FOLLOW_AUTHOR_OK', {
          authorUserId,
          following
        })
      })
      .catch((err) => {
        this.setActionRequestPending('followRequestMap', authorUserId, false)
        debugLog.warn('HOME', 'FOLLOW_AUTHOR_FAIL', {
          authorUserId,
          error: err && err.message ? err.message : String(err)
        })
        wx.showToast({ title: err.message || '关注失败', icon: 'none' })
      })
  },

  recordGlobalFollowState(userId, following) {
    if (!userId) return
    const app = getApp()
    if (!app.globalData.followStateChanges) app.globalData.followStateChanges = {}
    app.globalData.followStateChanges[userId] = !!following
    app.globalData.socialStateVersion = Number(app.globalData.socialStateVersion || 0) + 1
  },

  applyGlobalFollowState() {
    const app = getApp()
    const version = Number(app.globalData.socialStateVersion || 0)
    if (this.appliedSocialStateVersion === version) return
    const changes = app.globalData.followStateChanges || {}
    const keys = Object.keys(changes)
    this.appliedSocialStateVersion = version
    if (!keys.length || !(this.data.feed || []).length) return
    const updates = {}
    const feed = this.data.feed || []
    for (let i = 0; i < feed.length; i += 1) {
      const authorUserId = feed[i].authorUserId || ''
      if (!authorUserId || changes[authorUserId] === undefined) continue
      const following = !!changes[authorUserId]
      const canFollowAuthor = !following && !feed[i].authorSelf
      if (feed[i].authorFollowing !== following) updates[`feed[${i}].authorFollowing`] = following
      if (feed[i].canFollowAuthor !== canFollowAuthor) updates[`feed[${i}].canFollowAuthor`] = canFollowAuthor
      if (!following && feed[i].followConfirmVisible) updates[`feed[${i}].followConfirmVisible`] = false
    }
    if (this.feedAccount && Array.isArray(this.feedAccount.followingUserIds)) {
      const nextIds = this.feedAccount.followingUserIds.slice()
      for (let i = 0; i < keys.length; i += 1) {
        const userId = keys[i]
        const index = nextIds.indexOf(userId)
        if (changes[userId] && index < 0) nextIds.push(userId)
        if (!changes[userId] && index >= 0) nextIds.splice(index, 1)
      }
      this.feedAccount = Object.assign({}, this.feedAccount, { followingUserIds: nextIds })
    }
    if (Object.keys(updates).length) {
      debugLog.info('HOME', 'APPLY_GLOBAL_FOLLOW_STATE', {
        version,
        updateCount: Object.keys(updates).length
      })
      this.setData(updates)
    }
  },

  favorite(e) {
    const index = Number(e.currentTarget.dataset.index)
    const item = this.data.feed[index] || {}
    const videoId = item.videoId || item.id || ''
    this.logUserAction('FAVORITE_TAP', {
      index,
      videoId,
      currentFavorite: !!item.favorite
    })
    if (!videoId) {
      wx.showToast({ title: '视频不存在', icon: 'none' })
      return
    }
    if (this.isActionRequestPending('favoriteRequestMap', videoId)) {
      debugLog.info('HOME', 'FAVORITE_IGNORE_PENDING', { videoId })
      return
    }
    this.setActionRequestPending('favoriteRequestMap', videoId, true)
    this.interactionRequestId = (this.interactionRequestId || 0) + 1
    api.toggleFavorite(videoId, 'video')
      .then((res) => {
        this.setActionRequestPending('favoriteRequestMap', videoId, false)
        if (!res.ok) throw new Error(res.message)
        wx.showToast({ title: res.favorite ? '已收藏' : '已取消', icon: 'none' })
        this.updateFeedByVideoId(videoId, () => ({ favorite: !!res.favorite }))
        debugLog.info('HOME', 'FAVORITE_OK', {
          videoId,
          favorite: !!res.favorite
        })
      })
      .catch((err) => {
        this.setActionRequestPending('favoriteRequestMap', videoId, false)
        debugLog.warn('HOME', 'FAVORITE_FAIL', {
          videoId,
          error: err && err.message ? err.message : String(err)
        })
        wx.showToast({ title: '收藏失败', icon: 'none' })
      })
  },

  toggleLike(e) {
    const index = Number(e.currentTarget.dataset.index)
    const item = this.data.feed[index] || {}
    const videoId = item.videoId || item.id || ''
    this.logUserAction('LIKE_TAP', {
      index,
      videoId,
      currentLiked: !!item.liked,
      currentLikes: Number(item.likes || 0)
    })
    if (!videoId) {
      wx.showToast({ title: '视频不存在', icon: 'none' })
      return
    }
    if (this.isActionRequestPending('likeRequestMap', videoId)) {
      debugLog.info('HOME', 'LIKE_IGNORE_PENDING', { videoId })
      return
    }
    this.setActionRequestPending('likeRequestMap', videoId, true)
    this.interactionRequestId = (this.interactionRequestId || 0) + 1
    api.toggleLike('video', videoId)
      .then((res) => {
        this.setActionRequestPending('likeRequestMap', videoId, false)
        if (!res.ok) throw new Error(res.message)
        const liked = !!res.liked
        let nextLikes = 0
        this.updateFeedByVideoId(videoId, (feedItem) => {
          const likes = Math.max(0, Number(res.likes) || 0)
          nextLikes = likes
          return { liked, likes }
        })
        wx.showToast({ title: liked ? '已点赞' : '已取消', icon: 'none' })
        debugLog.info('HOME', 'LIKE_OK', {
          videoId,
          liked,
          likes: nextLikes
        })
      })
      .catch((err) => {
        this.setActionRequestPending('likeRequestMap', videoId, false)
        debugLog.warn('HOME', 'LIKE_FAIL', {
          videoId,
          error: err && err.message ? err.message : String(err)
        })
        wx.showToast({ title: err.message || '点赞失败', icon: 'none' })
      })
  },

  openComments(e) {
    const index = Number(e.currentTarget.dataset.index)
    const item = (this.data.feed || [])[index] || {}
    const videoId = normalizeVideoId(item.videoId || item.id || '')
    this.logUserAction('OPEN_COMMENTS', { videoId })
    if (!videoId) {
      wx.showToast({ title: '视频不存在', icon: 'none' })
      return
    }
    wx.navigateTo({ url: `/pages/comments/comments?targetType=video&targetId=${encodeURIComponent(videoId)}` })
  }
})