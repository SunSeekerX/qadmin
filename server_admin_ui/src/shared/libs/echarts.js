// echarts 按需导入，只包含项目实际使用的图表类型和组件
import { ref } from 'vue'
import * as echarts from 'echarts/core'
import { LineChart, GaugeChart, PieChart, HeatmapChart, BarChart } from 'echarts/charts'
import { TitleComponent, TooltipComponent, GridComponent, LegendComponent, VisualMapComponent, MarkLineComponent } from 'echarts/components'
import { CanvasRenderer } from 'echarts/renderers'

echarts.use([LineChart, GaugeChart, PieChart, HeatmapChart, BarChart, TitleComponent, TooltipComponent, GridComponent, LegendComponent, VisualMapComponent, MarkLineComponent, CanvasRenderer])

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
