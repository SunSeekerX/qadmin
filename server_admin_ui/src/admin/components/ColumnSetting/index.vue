<template>
  <el-popover placement="bottom-end" :width="220" trigger="click">
    <template #reference>
      <el-button :icon="Setting" circle title="列设置" />
    </template>
    <div class="flex flex-col gap-2">
      <div class="flex items-center justify-between">
        <span class="text-sm font-medium">列设置</span>
        <el-button link type="primary" @click="reset">重置</el-button>
      </div>
      <el-checkbox-group v-model="visibleKeys" class="flex flex-col gap-1">
        <el-checkbox
          v-for="col in columns"
          :key="col.key"
          :value="col.key"
          :disabled="col.fixed"
          class="!mr-0"
        >{{ col.label }}</el-checkbox>
      </el-checkbox-group>
    </div>
  </el-popover>
</template>

<script setup>
import { Setting } from '@element-plus/icons-vue'
import { computed, onMounted } from 'vue'

import { storage, columnSettingKey } from '@/shared/libs/storage/index.js'

// 通用列设置：v-model 绑可见列 key 数组；columns=[{key,label,fixed?,defaultVisible?}]
// storageKey 传则按位置记忆（走统一 storage 引擎，不裸碰 localStorage）
//
// [人工决策-2026-08-05 10:52:31] 自 llysc 同步，但持久化改走本项目 storage 引擎：
// llysc 原版直接 localStorage.setItem('admin_column_setting:' + key)，绕开了注册表与前缀隔离；
// 本项目的 storage 引擎负责前缀/混淆/area 隔离，裸调 localStorage 会让这份数据游离在注册表之外
const props = defineProps({
  columns: { type: Array, required: true },
  storageKey: { type: String, default: null },
})

const model = defineModel({ type: Array, default: () => [] })

const allKeys = computed(() => props.columns.map(c => c.key))
const defaultKeys = computed(() => props.columns.filter(c => c.defaultVisible !== false).map(c => c.key))

const visibleKeys = computed({
  get: () => model.value,
  set: (val) => {
    // fixed 列强制保留，且按 columns 顺序归一
    const set = new Set(val)
    for (const col of props.columns) if (col.fixed) set.add(col.key)
    const ordered = allKeys.value.filter(k => set.has(k))
    model.value = ordered
    if (props.storageKey) storage.set(columnSettingKey(props.storageKey), ordered)
  },
})

const reset = () => { visibleKeys.value = [...defaultKeys.value] }

onMounted(() => {
  if (props.storageKey) {
    const saved = storage.get(columnSettingKey(props.storageKey))
    if (Array.isArray(saved) && saved.length) {
      // 只保留仍存在的列 + 补 fixed，防列定义变更后脏数据
      const valid = new Set(allKeys.value)
      const set = new Set(saved.filter(k => valid.has(k)))
      for (const col of props.columns) if (col.fixed) set.add(col.key)
      model.value = allKeys.value.filter(k => set.has(k))
      return
    }
  }
  if (!model.value.length) model.value = [...defaultKeys.value]
})
</script>
