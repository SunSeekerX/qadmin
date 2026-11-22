module FrontendObservabilityWorker
  module_function
  def start
    @worker=Thread.new do
      loop do
        sleep 10
        begin
          Rails.application.executor.wrap { FrontendObservabilityService.maintain }
        rescue StandardError=>e
          warn e.full_message
        end
      end
    end
  end
  def stop
    @worker&.kill
    @worker&.join(2)
    @worker=nil
  end
end
