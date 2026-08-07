export const copyTextToClipboard = async (text) => {
  let asyncErr = null

  if (navigator.clipboard?.writeText) {
    try { await navigator.clipboard.writeText(text); return } catch (err) { asyncErr = err }
  }

  if (copyTextWithExecCommand(text)) return
  throw asyncErr ?? new Error('Clipboard API is not available')
}

export const copyBlobToClipboard = async (blob) => {
  if (!navigator.clipboard?.write || typeof ClipboardItem === 'undefined') {
    throw new Error('当前浏览器不支持图像剪贴板写入')
  }
  const resolvedBlob = await Promise.resolve(blob)
  await writeImageBlobToClipboard(resolvedBlob)
}

export const copyImageSourceToClipboard = async (src) => {
  if (!navigator.clipboard?.write || typeof ClipboardItem === 'undefined') {
    throw new Error('当前浏览器不支持图像剪贴板写入')
  }
  const resolvedSrc = await Promise.resolve(src)
  if (!resolvedSrc) throw new Error('Image source is not available')
  const resp = await fetch(resolvedSrc)
  if (!resp.ok) throw new Error(`图片加载失败：HTTP ${resp.status}`)
  const blob = await resp.blob()
  await writeImageBlobToClipboard(blob)
}

export const getClipboardFailureMessage = (fallback, err) => {
  if (isEmbeddedPage() && isClipboardPermissionError(err)) return '复制失败：内嵌页面未授予剪贴板权限'
  if (err instanceof Error && err.message.startsWith('当前浏览器不支持')) return `复制失败：${err.message}`
  return fallback
}

const writeImageBlobToClipboard = async (blob) => {
  if (!blob.type.startsWith('image/')) throw new Error('Clipboard item is not an image')

  const clipboardItems = {}
  const customType = `web ${blob.type}`

  if (isClipboardTypeSupported(customType)) clipboardItems[customType] = blob

  if (blob.type === 'image/png') {
    clipboardItems['image/png'] = blob
  } else if (isClipboardTypeSupported('image/png')) {
    clipboardItems['image/png'] = imageBlobToPng(blob)
  }

  if (!Object.keys(clipboardItems).length) throw new Error('当前浏览器不支持图像剪贴板写入')

  await navigator.clipboard.write([new ClipboardItem(clipboardItems)])
}

const isClipboardTypeSupported = (type) => {
  const supports = ClipboardItem.supports
  return supports ? supports(type) : type === 'image/png'
}

const imageBlobToPng = async (blob) => {
  const bitmap = await createImageBitmap(blob)
  try {
    const canvas = document.createElement('canvas')
    canvas.width = bitmap.width
    canvas.height = bitmap.height
    const ctx = canvas.getContext('2d')
    if (!ctx) throw new Error('Canvas is not available')
    ctx.drawImage(bitmap, 0, 0)
    return new Promise((resolve, reject) => {
      canvas.toBlob((b) => b ? resolve(b) : reject(new Error('PNG conversion failed')), 'image/png')
    })
  } finally {
    bitmap.close()
  }
}

const copyTextWithExecCommand = (text) => {
  const el = document.createElement('textarea')
  el.value = text
  el.setAttribute('readonly', '')
  Object.assign(el.style, { position: 'fixed', left: '-9999px', top: '0' })
  document.body.appendChild(el)
  el.select()
  el.setSelectionRange(0, el.value.length)
  try { return document.execCommand('copy') }
  catch { return false }
  finally { document.body.removeChild(el) }
}

const isEmbeddedPage = () => { try { return window.self !== window.top } catch { return true } }

const isClipboardPermissionError = (err) =>
  err instanceof Error && (err.name === 'NotAllowedError' || /permission|permissions policy|not allowed|denied/i.test(err.message))
