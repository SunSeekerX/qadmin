<template>
  <el-form>
    <el-form-item>
      <el-radio v-model="radioValue" :value="1"> 分钟，允许的通配符[, - * /] </el-radio>
    </el-form-item>

    <el-form-item>
      <el-radio v-model="radioValue" :value="2">
        周期从
        <el-input-number v-model="cycle01" :min="0" :max="58" /> -
        <el-input-number v-model="cycle02" :min="cycle01 + 1" :max="59" /> 分钟
      </el-radio>
    </el-form-item>

    <el-form-item>
      <el-radio v-model="radioValue" :value="3">
        从
        <el-input-number v-model="average01" :min="0" :max="58" /> 分钟开始， 每
        <el-input-number v-model="average02" :min="1" :max="59 - average01" /> 分钟执行一次
      </el-radio>
    </el-form-item>

    <el-form-item>
      <el-radio v-model="radioValue" :value="4">
        指定
        <el-select clearable v-model="checkboxList" placeholder="可多选" multiple :multiple-limit="10">
          <el-option v-for="item in 60" :key="item" :label="item - 1" :value="item - 1" />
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
  field: 'min',
  min: 0,
  max: 59,
})
</script>

<style lang="scss" scoped>
.el-input-number--small,
.el-select,
.el-select--small {
  margin: 0 0.2rem;
}

.el-select,
.el-select--small {
  width: 19.8rem;
}
</style>
