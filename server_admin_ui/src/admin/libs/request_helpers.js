const isPlainObject = (value) => Object.prototype.toString.call(value) === '[object Object]'

const cleanArray = (items) => items
  .map((item) => {
    if (item === '' || item === null || item === undefined) return undefined
    if (Array.isArray(item)) return cleanArray(item)
    if (isPlainObject(item)) return cleanPayload(item)
    return item
  })
  .filter((item) => item !== undefined)

export const cleanPayload = (payload) => {
  if (!payload || (!isPlainObject(payload) && !Array.isArray(payload))) return payload
  if (Array.isArray(payload)) return cleanArray(payload)
  const cleaned = {}
  Object.entries(payload).forEach(([key, value]) => {
    if (value === '' || value === null || value === undefined) return
    if (Array.isArray(value)) {
      const filtered = cleanArray(value)
      if (filtered.length > 0) cleaned[key] = filtered
      return
    }
    if (isPlainObject(value)) {
      const nested = cleanPayload(value)
      if (Object.keys(nested).length > 0) cleaned[key] = nested
      return
    }
    cleaned[key] = value
  })
  return cleaned
}
