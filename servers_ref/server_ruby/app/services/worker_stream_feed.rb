require 'json'
require 'thread'

class WorkerStreamFeed
  def self.instance
    @instance_mutex ||= Mutex.new
    @instance_mutex.synchronize do
      @instance ||= new.tap { |feed| at_exit { feed.close } }
    end
  end

  def initialize(collect: -> { WorkerQueryService.all_worker_metrics }, interval: 5)
    @collect = collect
    @interval = interval
    @mutex = Mutex.new
    @wake = ConditionVariable.new
    @subscribers = []
    @latest = nil
    @stopped = false
  end

  def subscribe
    queue = SizedQueue.new(1)
    @mutex.synchronize do
      if @stopped
        queue.close
      else
        @subscribers << queue
        queue.push(@latest) if @latest
        start_locked unless @thread
      end
    end
    queue
  end

  def unsubscribe(queue)
    @mutex.synchronize do
      @subscribers.delete(queue)
      queue.close
      @latest = nil if @subscribers.empty?
      @wake.signal
    end
  end

  def close
    thread = @mutex.synchronize do
      @stopped = true
      @subscribers.each(&:close)
      @subscribers.clear
      @latest = nil
      @wake.signal
      @thread
    end
    thread&.join(1)
  end

  def self.frame(previous, payload)
    return ": heartbeat\n\n" if previous == payload
    "event: #{previous.nil? ? 'snapshot' : 'patch'}\ndata: #{payload}\n\n"
  end

  private

  def start_locked
    @thread = Thread.new do
      loop do
        break if @mutex.synchronize { @stopped || @subscribers.empty? }
        payload = JSON.generate('cluster' => @collect.call)
        @mutex.synchronize do
          @latest = payload unless @subscribers.empty?
          @subscribers.each do |queue|
            queue.clear
            queue.push(payload, true)
          end
          @wake.wait(@mutex, @interval) unless @stopped || @subscribers.empty?
        end
      end
    rescue StandardError => error
      warn error.full_message
      @mutex.synchronize do
        @subscribers.each(&:close)
        @subscribers.clear
        @latest = nil
      end
    ensure
      @mutex.synchronize do
        @thread = nil
        start_locked unless @stopped || @subscribers.empty?
      end
    end
  end
end
