'use strict'

// UTF8仅做宿主字节搬运；微信不要求提供浏览器TextEncoder。
function encode(text) {
  const escaped = encodeURIComponent(String(text))
  const bytes = []
  for (let index = 0; index < escaped.length; index += 1) {
    if (escaped[index] === '%') {
      bytes.push(parseInt(escaped.slice(index + 1, index + 3), 16))
      index += 2
    } else bytes.push(escaped.charCodeAt(index))
  }
  return new Uint8Array(bytes)
}

function decode(bytes) {
  let text = ''
  for (let index = 0; index < bytes.length; index += 1) text += '%' + bytes[index].toString(16).padStart(2, '0')
  return decodeURIComponent(text)
}

function value(message, field, type, optional) {
  const result = message.getValue(0, field)
  if (!result && optional) return new Uint8Array(0)
  if (!result || result.type !== type) throw new Error('网关字段类型无效')
  return result.bytes
}

function text(message, field, optional) {
  return decode(value(message, field, 4, optional))
}

function integer(message, field) {
  const bytes = value(message, field, 1)
  if (bytes.length !== 4) throw new Error('网关整数长度无效')
  return new DataView(bytes.buffer, bytes.byteOffset, 4).getInt32(0, true)
}

function time(message, field) {
  const bytes = value(message, field, 2)
  if (bytes.length !== 8) throw new Error('网关时间长度无效')
  const view = new DataView(bytes.buffer, bytes.byteOffset, 8)
  const result = view.getUint32(0, true) + view.getUint32(4, true) * 4294967296
  if (!Number.isSafeInteger(result) || result < 0) throw new Error('网关时间超出安全范围')
  return result
}

function setText(message, field, text) { message.setValue(0, field, 4, encode(text)) }

function binary(input) {
  try {
    const view = ArrayBuffer.isView(input)
    const buffer = view ? input.buffer : input
    const size = Object.getOwnPropertyDescriptor(ArrayBuffer.prototype, 'byteLength').get.call(buffer)
    const offset = view ? input.byteOffset : 0
    const length = view ? input.byteLength : size
    return new Uint8Array(buffer, offset, length).slice()
  } catch (_) { return null }
}

module.exports = { encode, decode, value, text, integer, time, setText, binary }