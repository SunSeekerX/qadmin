import { computed, ref, watch } from 'vue'

export function useCronRangeField(props, emit, { field, min, max }) {
  const radioValue = ref(1)
  const cycle01 = ref(min)
  const cycle02 = ref(min + 1)
  const average01 = ref(min)
  const average02 = ref(1)
  const checkboxList = ref([])
  const checkCopy = ref([min])

  const cycleTotal = computed(() => {
    cycle01.value = props.check(cycle01.value, min, max - 1)
    cycle02.value = props.check(cycle02.value, cycle01.value + 1, max)
    return cycle01.value + '-' + cycle02.value
  })

  const averageTotal = computed(() => {
    average01.value = props.check(average01.value, min, max - 1)
    average02.value = props.check(average02.value, 1, max - average01.value)
    return average01.value + '/' + average02.value
  })

  const checkboxString = computed(() => checkboxList.value.join(','))

  function changeRadioValue(value) {
    if (value === '*') {
      radioValue.value = 1
    } else if (value.indexOf('-') > -1) {
      const indexArr = value.split('-')
      cycle01.value = Number(indexArr[0])
      cycle02.value = Number(indexArr[1])
      radioValue.value = 2
    } else if (value.indexOf('/') > -1) {
      const indexArr = value.split('/')
      average01.value = Number(indexArr[0])
      average02.value = Number(indexArr[1])
      radioValue.value = 3
    } else {
      checkboxList.value = [...new Set(value.split(',').map((item) => Number(item)))]
      radioValue.value = 4
    }
  }

  function onRadioChange() {
    switch (radioValue.value) {
      case 1:
        emit('update', field, '*', field)
        break
      case 2:
        emit('update', field, cycleTotal.value, field)
        break
      case 3:
        emit('update', field, averageTotal.value, field)
        break
      case 4:
        if (checkboxList.value.length === 0) {
          checkboxList.value.push(checkCopy.value[0])
        } else {
          checkCopy.value = checkboxList.value
        }
        emit('update', field, checkboxString.value, field)
        break
    }
  }

  watch(() => props.cron[field], (value) => changeRadioValue(value))
  watch([radioValue, cycleTotal, averageTotal, checkboxString], () => onRadioChange())

  return {
    radioValue,
    cycle01,
    cycle02,
    average01,
    average02,
    checkboxList,
  }
}
