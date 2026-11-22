require_relative 'boot'

require 'rails'
require 'active_record/railtie'
require 'action_controller/railtie'

# dotenv 加载 .env.development（启动引导，早于 Env 模块读取）
require 'dotenv'
Dotenv.load(File.expand_path("../.env.#{ENV['APP_ENV'] || 'development'}", __dir__))

Bundler.require(*Rails.groups)

# 进程 TZ 强制 UTC（DB 存 UTC，BIZ_TIMEZONE 仅用于显示/日界）
ENV['TZ'] = 'UTC'

# 业务代码单一配置入口。需在 Application 类体（fail-fast / CORS）前可用，故手动 require。
require_relative '../app/lib/env'

module QadminRuby
  class Application < Rails::Application
    config.load_defaults 7.1

    # app/lib 被 Rails 自动设为 Zeitwerk 自动加载根，env.rb / upload_size_guard.rb 已手动 require，
    # 需让 Zeitwerk 忽略避免重复定义。Rails.autoloaders 只在 Application 实例存在后可用（类体执行期
    # Rails.application 仍为 nil），故用 initializer 延迟到实例化后、Zeitwerk setup 前执行。
    require_relative '../app/lib/upload_size_guard'
    require_relative '../app/lib/frontend_observability_middleware'
    initializer 'qadmin.ignore_manual_loaded_files', before: :setup_main_autoloader do
      Rails.autoloaders.main.ignore(
        File.expand_path('../app/lib/env.rb', __dir__),
        File.expand_path('../app/lib/upload_size_guard.rb', __dir__),
        File.expand_path('../app/lib/frontend_observability_middleware.rb', __dir__)
      )
    end

    # API-only 模式：不加载 view/cookie/session 中间件
    config.api_only = true

    # 关键配置 fail-fast
    Env.validate!

    # 时区恒 UTC
    config.time_zone = 'UTC'
    config.active_record.default_timezone = :utc

    # CORS：dev 反射任意 Origin，prod 仅放行 Env.cors_origins
    config.middleware.insert_before 0, Rack::Cors do
      allow do
        if Env.dev?
          origins '*'
        else
          origins(*Env.cors_origins)
        end
        resource '*', headers: :any, methods: %i[get post put patch delete options head],
                      expose: %w[Authorization]
      end
    end
    config.middleware.insert_before 0, FrontendObservabilityMiddleware

    # 上传体积边界守卫：在 Rails 解析 multipart 前按「实际读取字节」硬卡上限（防分块上传绕过 Content-Length）
    # UploadSizeGuard 已在上方手动 require + Zeitwerk ignore（同 env.rb），此处直接挂载中间件
    config.middleware.use UploadSizeGuard
  end
end
