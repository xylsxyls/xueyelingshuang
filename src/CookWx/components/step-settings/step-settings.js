const settings = require('../../utils/stepSettings')
Component({
  properties: { active: Boolean, preparationSeconds: { type: Number, value: 5 }, stoveStarts: Array, stoveEnds: Array, disabled: Boolean },
  data: { hours: 0, minutes: 0, seconds: 5, starts: [], ends: [], expanded: false },
  observers: {
    'preparationSeconds, stoveStarts, stoveEnds': function (seconds, starts, ends) {
      const value = Math.max(0, Number(seconds) || 0)
      const ids = Array.from({ length: settings.MAX_STOVES }, (_, i) => i + 1)
      this.setData({ hours: Math.floor(value / 3600), minutes: Math.floor(value % 3600 / 60), seconds: value % 60,
        starts: ids.map(id => ({ id, checked: (starts || []).includes(id) })), ends: ids.map(id => ({ id, checked: (ends || []).includes(id) })) })
    }
  },
  methods: {
    toggle() { if (!this.data.disabled) this.setData({ expanded: !this.data.expanded }) },
    onTime(event) {
      if (this.data.disabled) return
      const field = event.currentTarget.dataset.field
      if (!['hours', 'minutes', 'seconds'].includes(field)) return
      const value = Math.max(0, Math.min(field === 'hours' ? 24 : 59, Math.floor(Number(event.detail.value) || 0)))
      this.setData({ [field]: value })
      this.emit(this.data.hours * 3600 + this.data.minutes * 60 + this.data.seconds, this.data.stoveStarts, this.data.stoveEnds)
    },
    onStoves(event) {
      if (this.data.disabled) return
      const values = settings.stoves(event.detail.value)
      const ends = event.currentTarget.dataset.kind === 'ends'
      this.emit(this.data.preparationSeconds, ends ? this.data.stoveStarts : values, ends ? values : this.data.stoveEnds)
    },
    emit(preparationSeconds, starts, ends) {
      this.triggerEvent('change', { preparationSeconds: this.data.active ? 0 : preparationSeconds,
        stoveStarts: settings.stoves(starts), stoveEnds: settings.stoves(ends) })
    }
  }
})