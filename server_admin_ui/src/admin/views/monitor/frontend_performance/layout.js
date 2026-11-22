import { computed } from 'vue'
import useAppStore from '@/admin/store/modules/app.js'
export const useMobile = () => {
  const store = useAppStore()
  const isMobile = computed(() => store.device === 'mobile')
  return { isMobile, labelPosition: computed(() => isMobile.value ? 'top' : 'left') }
}
