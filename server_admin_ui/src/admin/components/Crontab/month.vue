<template>
  <el-form>
    <el-form-item>
      <el-radio v-model="radioValue" :value="1"> 月，允许的通配符[, - * /] </el-radio>
    </el-form-item>

    <el-form-item>
      <el-radio v-model="radioValue" :value="2">
        周期从
        <el-input-number v-model="cycle01" :min="1" :max="11" /> -
        <el-input-number v-model="cycle02" :min="cycle01 + 1" :max="12" /> 月
      </el-radio>
    </el-form-item>

    <el-form-item>
      <el-radio v-model="radioValue" :value="3">
        从
        <el-input-number v-model="average01" :min="1" :max="11" /> 月开始，每
        <el-input-number v-model="average02" :min="1" :max="12 - average01" /> 月月执行一次
      </el-radio>
    </el-form-item>

    <el-form-item>
      <el-radio v-model="radioValue" :value="4">
        指定
        <el-select clearable v-model="checkboxList" placeholder="可多选" multiple :multiple-limit="8">
          <el-option v-for="item in monthList" :key="item.key" :label="item.value" :value="item.key" />
        </el-select>
      </el-radio>
    </el-form-item>
  </el-form>
</template>

<script setup>
import { useCronRangeField } from './use_cron_field.js'

const emit = defineEmits(['update'])
const props = defineProps({
  cron: {
    type: Object,
    default: {
      second: '*',
      min: '*',
      hour: '*',
      day: '*',
      month: '*',
      week: '?',
      year: '',
    },
  },
  check: {
    type: Function,
    default: () => {},
  },
})
const { radioValue, cycle01, cycle02, average01, average02, checkboxList } = useCronRangeField(props, emit, {
  field: 'month',
  min: 1,
  max: 12,
})
const monthList = ref([
  { key: 1, value: '一月' },
  { key: 2, value: '二月' },
  { key: 3, value: '三月' },
  { key: 4, value: '四月' },
  { key: 5, value: '五月' },
  { key: 6, value: '六月' },
  { key: 7, value: '七月' },
  { key: 8, value: '八月' },
  { key: 9, value: '九月' },
  { key: 10, value: '十月' },
  { key: 11, value: '十一月' },
  { key: 12, value: '十二月' },
])
</script>

<style lang="scss" scoped>
.el-input-number--small,
.el-select,
.el-select--small {
  margin: 0 0.2rem;
}

.el-select,
.el-select--small {
  width: 18.8rem;
}
</style>
