<template>
  <div>
    <el-dropdown trigger="click" @command="handleSetSize">
      <div class="flex items-center" :style="{ fontSize: 'var(--admin-navbar-icon-size)' }">
        <Icon icon="lucide:a-large-small" />
      </div>
      <template #dropdown>
        <el-dropdown-menu>
          <el-dropdown-item
            v-for="item of sizeOptions"
            :key="item.value"
            :disabled="size === item.value"
            :command="item.value"
          >
            {{ item.label }}
          </el-dropdown-item>
        </el-dropdown-menu>
      </template>
    </el-dropdown>
  </div>
</template>

<script setup>
import useAppStore from '@/admin/store/modules/app.js'

const appStore = useAppStore()
const size = computed(() => appStore.size)
// 紧凑(small)是后台默认设计语言, 排最前; 另两档供临时放大看清用
const sizeOptions = ref([
  { label: '紧凑', value: 'small' },
  { label: '标准', value: 'default' },
  { label: '宽松', value: 'large' },
])

// main.js 的 app.use(ElementPlus, computed) 响应式读 appStore.size, 改完即时重渲染, 不刷新页面
const handleSetSize = (value) => appStore.setSize(value)
</script>
