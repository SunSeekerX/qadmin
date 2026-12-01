class WorkerStreamController < ApplicationController
  include ActionController::Live

  def show
    validate_stream_access!
    response.headers['Content-Type'] = 'text/event-stream'
    response.headers['Cache-Control'] = 'no-cache, no-transform'
    response.headers['X-Accel-Buffering'] = 'no'
    response.headers['Last-Modified'] = Time.now.httpdate
    feed = WorkerStreamFeed.instance
    subscription = feed.subscribe
    previous = nil
    begin
      while (payload = subscription.pop)
        validate_stream_access!
        response.stream.write(WorkerStreamFeed.frame(previous, payload))
        previous = payload
      end
    rescue ActionController::Live::ClientDisconnected, IOError
      # 客户端断开后释放订阅，不让采样线程持续运行。
    rescue StandardError => error
      warn error.full_message
    ensure
      feed.unsubscribe(subscription)
      response.stream.close
    end
  end

  private

  def validate_stream_access!
    ActiveRecord::Base.connection_pool.with_connection do
      authenticate!
      TenantService.valid_tenant(tenant_id, lang: req_lang) if TenantContext.enabled?
      require_permissions!('monitor:resource:list')
    end
  end
end
