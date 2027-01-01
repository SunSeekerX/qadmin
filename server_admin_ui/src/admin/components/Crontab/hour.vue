<template>
  <el-form>
    <el-form-item>
      <el-radio v-model="radioValue" :value="1"> 小时，允许的通配符[, - * /] </el-radio>
    </el-form-item>

    <el-form-item>
      <el-radio v-model="radioValue" :value="2">
        周期从
        <el-input-number v-model="cycle01" :min="0" :max="22" class="mx-[0.2rem]" /> -
        <el-input-number v-model="cycle02" :min="cycle01 + 1" :max="23" class="mx-[0.2rem]" /> 时
      </el-radio>
    </el-form-item>

    <el-form-item>
      <el-radio v-model="radioValue" :value="3">
        从
        <el-input-number v-model="average01" :min="0" :max="22" class="mx-[0.2rem]" /> 时开始，每
        <el-input-number v-model="average02" :min="1" :max="23 - average01" class="mx-[0.2rem]" /> 小时执行一次
      </el-radio>
    </el-form-item>

    <el-form-item>
      <el-radio v-model="radioValue" :value="4">
        指定
        <el-select clearable v-model="checkboxList" placeholder="可多选" multiple :multiple-limit="10" class="mx-[0.2rem] field-w-[18.8rem]">
          <el-option v-for="item in 24" :key="item" :label="item - 1" :value="item - 1" />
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
  field: 'hour',
  min: 0,
  max: 23,
})
</script>
