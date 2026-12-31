const decodeJwtPayload = (token) => {
  try {
    const seg = (token || '').split('.')[1]
    if (!seg) return null
    const b64 = seg.replace(/-/g, '+').replace(/_/g, '/')
    const payload = JSON.parse(atob(b64 + '='.repeat((4 - (b64.length % 4)) % 4)))
    return payload && typeof payload === 'object' ? payload : null
  } catch (e) {
    console.error(e)
    return null
  }
}

let lastToken
let lastTouchedAt = 0

export const noteSessionTouched = (token) => {
  lastToken = token
  lastTouchedAt = Date.now()
}

export const startSessionKeepalive = (getToken, heartbeat) => {
  let pending = false
  const check = async () => {
    const path = window.location.pathname
    if (pending || document.visibilityState !== 'visible' || !/^\/admin(?:\/|$)/.test(path)) return
    if (path === '/admin/login' || path === '/admin/register') return
    const token = getToken()
    const payload = decodeJwtPayload(token)
    const now = Date.now()
    if (!(payload?.idle > 0 && payload.exp * 1000 > now)) return
    const interval = Math.min(15 * 60 * 1000, payload.idle * 1000 / 3)
    if (lastToken === token && now - lastTouchedAt < interval) return
    pending = true
    try {
      await heartbeat()
      if (getToken() === token) noteSessionTouched(token)
    } finally {
      pending = false
    }
  }
  document.addEventListener('visibilitychange', check)
  window.addEventListener('focus', check)
  return () => {
    document.removeEventListener('visibilitychange', check)
    window.removeEventListener('focus', check)
  }
}
