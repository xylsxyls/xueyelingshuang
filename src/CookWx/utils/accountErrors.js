'use strict'

const messages = Object.freeze({
  1: '账号参数不正确', 2: '账号、密码或验证信息不正确', 3: '账号或手机已被使用',
  4: '验证已过期，请重新验证', 5: '账号服务暂不可用', 6: '操作过于频繁，请稍后重试',
  7: '答案不正确，请重试', 8: '本题尝试次数已用完', 9: '未找到账号或订单',
  10: '服务器尚未开放此渠道', 11: '当前没有有效VIP', 12: '账号服务数据库暂不可用，请稍后重试',
  13: '账号服务时间异常，请稍后重试', 14: '操作已取消，请重试'
})

function errorText(error) {
  return messages[error && error.accountResult] || (error && error.message) || '操作失败，请重试'
}

module.exports = { errorText }