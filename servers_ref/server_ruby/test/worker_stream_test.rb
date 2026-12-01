require 'minitest/autorun'
require 'timeout'
require 'action_controller/api'
require 'action_controller/metal/live'
require 'active_record'
require_relative '../app/services/worker_stream_feed'
require_relative '../app/lib/tenant_context'

module Env
  class << self
    attr_accessor :tenant_enabled
    def tenant_enable? = !!tenant_enabled
  end
end
module I18nCatalog
  DEFAULT_LANG = 'zh-CN'
end
BizError = ->(code, **) { RuntimeError.new(code) }
class SysTenant
  class << self
    attr_accessor :row
    def where(**) = self
    def first = row
  end
end
require_relative '../app/services/tenant_service'

class ApplicationController < ActionController::API
  def authenticate!; end
  def require_permissions!(_permission); end
  def tenant_id = 7
  def req_lang = 'zh-CN'
end
require_relative '../app/controllers/worker_stream_controller'

class WorkerStreamTest < Minitest::Test
  def take(queue) = Timeout.timeout(2) { queue.pop }

  def setup
    @original_pool = ActiveRecord::Base.method(:connection_pool)
    @pool = Object.new
    @pool.instance_variable_set(:@leased, 0)
    @pool.define_singleton_method(:with_connection) do |&operation|
      @leased += 1
      operation.call
    ensure
      @leased -= 1
    end
    @pool.define_singleton_method(:leased) { @leased }
    pool = @pool
    ActiveRecord::Base.define_singleton_method(:connection_pool) { pool }
  end

  def teardown
    Env.tenant_enabled = false
    SysTenant.row = nil
    assert_equal 0, @pool.leased, 'long-lived streams must return their authentication connection'
    ActiveRecord::Base.define_singleton_method(:connection_pool, @original_pool)
  end

  def test_shared_bounded_feed_and_shutdown
    samples = 0
    metric = 1
    feed = WorkerStreamFeed.new(collect: -> { samples += 1; { 'workers' => [], 'metrics' => { 'cpu' => metric }, 'slots' => {} } }, interval: 0.02)
    first = feed.subscribe
    first_value = take(first)
    second = feed.subscribe
    assert_equal first_value, take(second)
    assert_equal ['cluster'], JSON.parse(first_value).keys
    assert_equal 1, samples
    metric = 2
    updated = take(first)
    assert_equal 2, JSON.parse(updated)['cluster']['metrics']['cpu']
    sleep 0.08
    assert_equal 1, second.length, 'slow readers retain only the newest snapshot'
    feed.unsubscribe(first)
    feed.unsubscribe(second)
    count = samples
    sleep 0.05
    assert_equal count, samples, 'last unsubscribe stops sampling'
    restarted = feed.subscribe
    assert_match(/^event: snapshot/, WorkerStreamFeed.frame(nil, take(restarted)))
    feed.close
    assert_nil take(restarted)
  ensure
    feed&.close
  end

  def test_frame_changes_heartbeat_and_empty_workers
    first = JSON.generate('cluster' => { 'workers' => [{ 'id' => 'go_1' }], 'metrics' => {}, 'slots' => {} })
    empty = JSON.generate('cluster' => { 'workers' => [], 'metrics' => {}, 'slots' => {} })
    assert_match(/^event: snapshot/, WorkerStreamFeed.frame(nil, first))
    assert_equal ": heartbeat\n\n", WorkerStreamFeed.frame(first, first)
    assert_match(/^event: patch/, WorkerStreamFeed.frame(first, empty))
    assert_match(/^event: snapshot/, WorkerStreamFeed.frame(nil, empty))
  end

  def test_controller_checks_resource_permission_each_frame_and_closes_on_revocation
    frames = Queue.new
    3.times { frames << '{"cluster":{"workers":[],"metrics":{},"slots":{}}}' }
    writes = []
    stream = Object.new
    stream.define_singleton_method(:write) { |value| writes << value }
    stream.define_singleton_method(:close) { @closed = true }
    stream.define_singleton_method(:closed?) { @closed }
    response = Struct.new(:headers, :stream).new({}, stream)
    feed = Object.new
    unsubscribed = false
    feed.define_singleton_method(:subscribe) { frames }
    feed.define_singleton_method(:unsubscribe) { |queue| unsubscribed = queue.equal?(frames) }
    controller = WorkerStreamController.new
    controller.define_singleton_method(:response) { response }
    auth_checks = 0
    permissions = []
    controller.define_singleton_method(:authenticate!) { auth_checks += 1 }
    controller.define_singleton_method(:require_permissions!) do |permission|
      permissions << permission
      raise 'permission revoked' if permissions.length == 3
    end
    original = WorkerStreamFeed.instance_variable_get(:@instance)
    WorkerStreamFeed.instance_variable_set(:@instance, feed)
    capture_io { controller.show }
    assert_equal 3, auth_checks
    assert_equal ['monitor:resource:list'] * 3, permissions
    assert_equal 1, writes.length
    assert_match(/^event: snapshot/, writes.first)
    assert unsubscribed
    assert stream.closed?
  ensure
    WorkerStreamFeed.instance_variable_set(:@instance, original)
  end

  def test_controller_rejects_expired_tenant_before_subscribing
    Env.tenant_enabled = true
    SysTenant.row = Struct.new(:status, :expire_time, :name).new('0', Time.now.utc - 1, 'Expired tenant')
    error = assert_raises(RuntimeError) { WorkerStreamController.new.show }
    assert_equal 'TENANT_EXPIRED', error.message
  end

  def test_controller_stops_after_tenant_expiration_or_freeze
    Env.tenant_enabled = true
    [:expire_time, :status].each do |field|
      tenant = Struct.new(:status, :expire_time, :name).new('0', Time.now.utc + 60, 'Tenant')
      SysTenant.row = tenant
      frames = Queue.new
      3.times { frames << '{"cluster":{"workers":[],"metrics":{},"slots":{}}}' }
      writes = []
      stream = Object.new
      stream.define_singleton_method(:write) do |value|
        raise 'authentication connection was retained during stream writes' unless ActiveRecord::Base.connection_pool.leased.zero?
        writes << value
        tenant.public_send("#{field}=", field == :expire_time ? Time.now.utc - 1 : '1')
      end
      stream.define_singleton_method(:close) { @closed = true }
      stream.define_singleton_method(:closed?) { @closed }
      response = Struct.new(:headers, :stream).new({}, stream)
      feed = Object.new
      unsubscribed = false
      feed.define_singleton_method(:subscribe) { frames }
      feed.define_singleton_method(:unsubscribe) { |queue| unsubscribed = queue.equal?(frames) }
      controller = WorkerStreamController.new
      controller.define_singleton_method(:response) { response }
      original = WorkerStreamFeed.instance_variable_get(:@instance)
      begin
        WorkerStreamFeed.instance_variable_set(:@instance, feed)
        _out, errors = capture_io { controller.show }
        assert_equal 1, writes.length, "#{field} change must prevent all subsequent frames"
        assert_match(field == :expire_time ? /TENANT_EXPIRED/ : /TENANT_DISABLED/, errors)
        assert unsubscribed
        assert stream.closed?
      ensure
        WorkerStreamFeed.instance_variable_set(:@instance, original)
      end
    end
  end
end
