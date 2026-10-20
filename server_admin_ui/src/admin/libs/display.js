import { createDisplayPreferences } from '@/shared/libs/use_display_preferences.js'
import { SysKeys } from '@/shared/libs/storage/index.js'

const display = createDisplayPreferences(SysKeys.displayPreferences)
export const useAdminDisplay = () => display
