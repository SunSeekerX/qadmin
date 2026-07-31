<!-- src/views/biz/components/save_fab.vue -->
<!-- biz 管理长表单页通用保存按钮: 作为内容区顶部第一个元素进文档流占位, sticky 吸附滚动容器顶常驻, 免滚到底 -->
<!-- 用法: <SaveFab :loading="saving" :disabled="!ready" @save="handleSave" /> -->
<!-- 注意: 别放进 el-tab-pane(el-tabs__content 是 overflow:hidden, pane 内 sticky 失效退化为普通行, 仅 pane 内容短时可接受); 行内空白区 pointer-events 穿透, 吸顶后不挡下方内容点击 -->
<template>
  <div class="sticky top-2 z-20 mb-2 flex justify-end pointer-events-none">
    <el-button type="primary" round class="pointer-events-auto shadow-sm" :loading="loading" :disabled="disabled" @click="emit('save')">
      <i class="i-lucide-save w-4 h-4 mr-1" />{{ text }}
    </el-button>
  </div>
</template>

<script setup>
defineProps({
  loading: { type: Boolean, default: false },
  disabled: { type: Boolean, default: false },
  text: { type: String, default: '保存' },
})
const emit = defineEmits(['save'])
</script>
