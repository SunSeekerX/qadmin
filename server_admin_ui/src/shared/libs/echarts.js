// echarts 按需导入，只包含项目实际使用的图表类型和组件
import { ref } from 'vue'
import * as echarts from 'echarts/core'
import { LineChart, GaugeChart, PieChart, HeatmapChart, BarChart } from 'echarts/charts'
import { TitleComponent, TooltipComponent, GridComponent, LegendComponent, VisualMapComponent, MarkLineComponent } from 'echarts/components'
import { CanvasRenderer } from 'echarts/renderers'

echarts.use([LineChart, GaugeChart, PieChart, HeatmapChart, BarChart, TitleComponent, TooltipComponent, GridComponent, LegendComponent, VisualMapComponent, MarkLineComponent, CanvasRenderer])

// Canvas 不继承 DOM 字体; 所有图表统一跟随界面字体.
const requestedFonts = new WeakSet()
const fontName = (family) => family.trim().replace(/^['"]|['"]$/g, '').toLowerCase()
const readChartFont = () => {
  const families = getComputedStyle(document.documentElement).getPropertyValue('--t-font-family').split(',')
  const selected = new Set(families.map(fontName))
  const pending = new Set()
  // ZRender 按字体名缓存尺寸; 未就绪字体先从图表字体栈移除, 避免缓存回退字体的错误宽度.
  for (const face of document.fonts) {
    const name = fontName(face.family)
    if (!selected.has(name) || face.status === 'loaded') continue
    pending.add(name)
    if (!requestedFonts.has(face)) {
      requestedFonts.add(face)
      face.load().catch(error => console.error('[echarts] font load failed', face.family, error))
    }
  }
  return families.filter(family => !pending.has(fontName(family))).join(',').trim() || 'sans-serif'
}
echarts.registerPreprocessor((option) => {
  option.textStyle = { ...option.textStyle, fontFamily: readChartFont() }
})
let chartFont = readChartFont()
let fontFrame = 0
const refreshChartFont = () => {
  cancelAnimationFrame(fontFrame)
  fontFrame = requestAnimationFrame(() => {
    const fontFamily = readChartFont()
    if (fontFamily === chartFont) return
    chartFont = fontFamily
    for (const element of document.querySelectorAll('[_echarts_instance_]')) {
      echarts.getInstanceByDom(element)?.setOption({ textStyle: { fontFamily } }, { lazyUpdate: true })
    }
  })
}
new MutationObserver(refreshChartFont).observe(document.documentElement, {
  attributes: true,
  attributeFilter: ['data-display-font-family', 'data-theme', 'data-client-theme', 'style'],
})
// 字体所有分片就绪后重新启用原字体栈, 触发重新测量并保留图表实例与交互状态.
document.fonts.addEventListener('loadingdone', refreshChartFont)

// 暗色判定: 观察 html.dark class 变化(admin dark_mode 切换时增删该 class), 不直接依赖 admin 的 dark_mode 模块
const readDark = () => document.documentElement.classList.contains('dark')
export const chartDarkMode = ref(readDark())
if (typeof MutationObserver !== 'undefined') {
  new MutationObserver(() => { chartDarkMode.value = readDark() }).observe(document.documentElement, { attributes: true, attributeFilter: ['class'] })
}

export const getChartColors = () => ({
  textColor: chartDarkMode.value ? '#a0a0b0' : '#666',
  gridColor: chartDarkMode.value ? 'rgba(255,255,255,0.08)' : 'rgba(0,0,0,0.08)',
  tooltipBg: chartDarkMode.value ? 'rgba(30,30,45,0.95)' : 'rgba(50,50,50,0.7)',
  tooltipText: chartDarkMode.value ? '#e0e0e0' : '#fff',
})

export { echarts }
