<template>
  <div class="top-right-btn">
    <div class="flex flex-wrap items-center gap-1">
      <el-button type="primary" plain icon="Refresh" @click="refresh()">刷新</el-button>
      <el-button v-if="columns" icon="Menu" class="!ml-0" @click="showColumn()">显隐列</el-button>
    </div>
    <el-dialog :title="title" v-model="open" width="min(680px, 95vw)" append-to-body>
      <el-transfer :titles="['显示', '隐藏']" v-model="value" :data="columns" @change="dataChange"></el-transfer>
    </el-dialog>
  </div>
</template>

<script setup>
const props = defineProps({
  columns: {
    type: Array,
  },
})

const emits = defineEmits(['queryTable'])

// 显隐数据
const value = ref([])
// 弹出层标题
const title = ref('显示/隐藏')
// 是否显示弹出层
const open = ref(false)

// 刷新
function refresh() {
  emits('queryTable')
}

// 右侧列表元素变化
function dataChange(data) {
  for (let item in props.columns) {
    const key = props.columns[item].key
    props.columns[item].visible = !data.includes(key)
  }
}

// 打开显隐列dialog
function showColumn() {
  open.value = true
}

// 显隐列初始默认隐藏列
for (let item in props.columns) {
  if (props.columns[item].visible === false) {
    value.value.push(parseInt(item))
  }
}
</script>

<style lang="scss" scoped>
:deep(.el-transfer__button) {
  display: block;
  margin-left: 0;
  border-radius: 50%;
}

:deep(.el-transfer__button:first-child) {
  margin-bottom: 10px;
}

.my-el-transfer {
  text-align: center;
}
</style>
