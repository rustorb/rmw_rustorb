//! The questions of the rmw graph functions, answered from the ROS 2
//! graph of rustorb-dds-ros2 (DDS discovery and `ros_discovery_info`).
//!
//! The answers are kept in a form the C++ side reads without owning
//! memory of Rust: rows of strings ([`Rows`]) and a list of endpoints
//! ([`Endpoints`]).

use std::collections::{BTreeMap, BTreeSet};
use std::ffi::{CString, c_char};
use std::time::Duration;

use rustorb_dds::{DurabilityKind, LivelinessKind, ReliabilityKind};
use rustorb_dds_ros2::graph::NamesAndTypes;
use rustorb_dds_ros2::names::service_to_dds;
use rustorb_dds_ros2::{EndpointQos, Graph, GraphEndpoint, GraphHistory, TypeHash};

use crate::services::SERVICE_TYPE_HASH_KEY;

use crate::entities::{INFINITE, Qos};

/// What ROS 2 shows for the node of an endpoint whose participant did
/// not say which node owns it.
pub const NODE_NAME_UNKNOWN: &str = "_NODE_NAME_UNKNOWN_";
/// As [`NODE_NAME_UNKNOWN`], for the namespace.
pub const NODE_NAMESPACE_UNKNOWN: &str = "_NODE_NAMESPACE_UNKNOWN_";

fn c(s: &str) -> CString {
    CString::new(s.replace('\0', " ")).unwrap_or_default()
}

/// Rows of strings.
#[derive(Debug, Default, PartialEq, Eq)]
pub struct Rows(pub Vec<Vec<CString>>);

impl Rows {
    fn of_names_and_types(map: NamesAndTypes) -> Rows {
        Rows(
            map.into_iter()
                .map(|(name, types)| {
                    let mut row = vec![c(&name)];
                    row.extend(types.iter().map(|t| c(t)));
                    row
                })
                .collect(),
        )
    }

    /// The string `column` of row `row`, or null.
    pub fn get(&self, row: usize, column: usize) -> *const c_char {
        self.0
            .get(row)
            .and_then(|r| r.get(column))
            .map_or(std::ptr::null(), |s| s.as_ptr())
    }
}

/// Which names and types, or which endpoints, are asked for.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    /// Topics: publishers and subscriptions.
    Topics,
    /// Services: servers and clients.
    Services,
    /// Publishers.
    Publishers,
    /// Subscriptions.
    Subscriptions,
    /// Servers of services.
    Servers,
    /// Clients of services.
    Clients,
}

impl Kind {
    /// From the number the C++ side passes.
    pub fn from_u32(n: u32) -> Option<Kind> {
        Some(match n {
            0 => Kind::Topics,
            1 => Kind::Services,
            2 => Kind::Publishers,
            3 => Kind::Subscriptions,
            4 => Kind::Servers,
            5 => Kind::Clients,
            _ => return None,
        })
    }
}

/// HISTORY not known (DDS discovery does not tell it).
pub const HISTORY_UNKNOWN: u8 = 0;
/// KEEP_LAST.
pub const HISTORY_KEEP_LAST: u8 = 1;
/// KEEP_ALL.
pub const HISTORY_KEEP_ALL: u8 = 2;

/// LIVELINESS AUTOMATIC.
pub const LIVELINESS_AUTOMATIC: u8 = 0;
/// LIVELINESS MANUAL_BY_TOPIC.
pub const LIVELINESS_MANUAL_BY_TOPIC: u8 = 1;
/// A LIVELINESS kind ROS 2 has no name for (MANUAL_BY_PARTICIPANT).
pub const LIVELINESS_OTHER: u8 = 2;

/// A publisher or a subscription of a topic, for the C++ side. The
/// strings are owned by the [`Endpoints`] it was read from.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct EndpointInfo {
    /// The name of its node, or [`NODE_NAME_UNKNOWN`].
    pub node_name: *const c_char,
    /// The namespace of its node, or [`NODE_NAMESPACE_UNKNOWN`].
    pub node_namespace: *const c_char,
    /// The type.
    pub type_name: *const c_char,
    /// The version of the type hash, 0 when it announced none.
    pub hash_version: u8,
    /// The type hash.
    pub hash: [u8; 32],
    /// Its GID.
    pub gid: [u8; 16],
    /// RELIABLE, or else BEST_EFFORT.
    pub reliable: bool,
    /// TRANSIENT_LOCAL (or more), or else VOLATILE.
    pub transient_local: bool,
    /// `HISTORY_*`.
    pub history: u8,
    /// `LIVELINESS_*`.
    pub liveliness: u8,
    /// The depth of KEEP_LAST.
    pub depth: usize,
    /// The deadline in nanoseconds, or [`INFINITE`].
    pub deadline_ns: u64,
    /// The lifespan in nanoseconds, or [`INFINITE`].
    pub lifespan_ns: u64,
    /// The liveliness lease in nanoseconds, or [`INFINITE`].
    pub lease_ns: u64,
}

struct Endpoint {
    node_name: CString,
    node_namespace: CString,
    type_name: CString,
    hash: Option<(u8, [u8; 32])>,
    gid: [u8; 16],
    qos: EndpointQos,
}

/// The publishers or the subscriptions of a topic.
#[derive(Default)]
pub struct Endpoints(Vec<Endpoint>);

fn ns(d: Option<Duration>) -> u64 {
    d.map_or(INFINITE, |d| {
        u64::try_from(d.as_nanos()).unwrap_or(INFINITE - 1)
    })
}

impl Endpoints {
    /// How many.
    pub fn len(&self) -> usize {
        self.0.len()
    }

    /// Whether there is none.
    pub fn is_empty(&self) -> bool {
        self.0.is_empty()
    }

    /// The endpoint `index`.
    pub fn get(&self, index: usize) -> Option<EndpointInfo> {
        let e = self.0.get(index)?;
        let (hash_version, hash) = e.hash.unwrap_or((0, [0; 32]));
        let (history, depth) = match e.qos.history {
            GraphHistory::Unknown => (HISTORY_UNKNOWN, 0),
            GraphHistory::KeepLast(depth) => (HISTORY_KEEP_LAST, depth),
            GraphHistory::KeepAll => (HISTORY_KEEP_ALL, 0),
        };
        Some(EndpointInfo {
            node_name: e.node_name.as_ptr(),
            node_namespace: e.node_namespace.as_ptr(),
            type_name: e.type_name.as_ptr(),
            hash_version,
            hash,
            gid: e.gid,
            reliable: e.qos.reliability == ReliabilityKind::Reliable,
            transient_local: e.qos.durability != DurabilityKind::Volatile,
            history,
            liveliness: match e.qos.liveliness {
                LivelinessKind::Automatic => LIVELINESS_AUTOMATIC,
                LivelinessKind::ManualByTopic => LIVELINESS_MANUAL_BY_TOPIC,
                _ => LIVELINESS_OTHER,
            },
            depth,
            deadline_ns: ns(e.qos.deadline),
            lifespan_ns: ns(e.qos.lifespan),
            lease_ns: ns(e.qos.liveliness_lease),
        })
    }
}

/// What the graph keeps of the QoS an endpoint of ours was made with.
pub fn endpoint_qos(qos: &Qos) -> EndpointQos {
    let duration = |ns: u64| (ns != INFINITE).then(|| Duration::from_nanos(ns));
    EndpointQos {
        reliability: if qos.reliable {
            ReliabilityKind::Reliable
        } else {
            ReliabilityKind::BestEffort
        },
        durability: if qos.transient_local {
            DurabilityKind::TransientLocal
        } else {
            DurabilityKind::Volatile
        },
        history: if qos.keep_all {
            GraphHistory::KeepAll
        } else {
            GraphHistory::KeepLast(qos.depth.max(1))
        },
        deadline: duration(qos.deadline_ns),
        lifespan: duration(qos.lifespan_ns),
        liveliness: if qos.manual_liveliness {
            LivelinessKind::ManualByTopic
        } else {
            LivelinessKind::Automatic
        },
        liveliness_lease: duration(qos.lease_ns),
    }
}

/// The name, the namespace and the enclave of each node.
pub fn node_names(graph: &Graph) -> Rows {
    let mut rows: Vec<Vec<CString>> = graph
        .nodes
        .iter()
        .map(|n| vec![c(&n.name), c(&n.namespace), c(&n.enclave)])
        .collect();
    rows.sort();
    Rows(rows)
}

/// Whether the graph has a node `name` in `namespace`.
pub fn has_node(graph: &Graph, namespace: &str, name: &str) -> bool {
    graph
        .nodes
        .iter()
        .any(|n| n.namespace == namespace && n.name == name)
}

/// The names and the types of `kind`: of the whole graph, or of the
/// endpoints of the node (`namespace`, `name`). Each row is a name and
/// then its types.
///
/// With `no_demangle` (topics only) the names and types are those of
/// DDS, and every DDS topic counts, those of services and of programs
/// that are not ROS 2 too.
pub fn names_and_types(
    graph: &Graph,
    kind: Kind,
    node: Option<(&str, &str)>,
    no_demangle: bool,
) -> Rows {
    if no_demangle {
        let writers = match kind {
            Kind::Topics => None,
            Kind::Publishers => Some(true),
            Kind::Subscriptions => Some(false),
            // Services have no names of DDS: there are two topics each.
            _ => return names_and_types(graph, kind, node, false),
        };
        let mut map: BTreeMap<&str, BTreeSet<&str>> = BTreeMap::new();
        for e in &graph.endpoints {
            let of_node = node.is_none_or(|(namespace, name)| {
                e.node
                    .as_ref()
                    .is_some_and(|(ns, n)| ns == namespace && n == name)
            });
            if of_node && writers.is_none_or(|w| e.writer == w) {
                map.entry(&e.dds_topic).or_default().insert(&e.dds_type);
            }
        }
        return Rows(
            map.into_iter()
                .map(|(name, types)| {
                    let mut row = vec![c(name)];
                    row.extend(types.into_iter().map(c));
                    row
                })
                .collect(),
        );
    }
    let (namespace, name) = node.unwrap_or(("", ""));
    Rows::of_names_and_types(match (kind, node.is_some()) {
        (Kind::Topics, _) => graph.topic_names_and_types(),
        (Kind::Services, _) => graph.service_names_and_types(),
        (Kind::Publishers, true) => graph.publisher_names_and_types_by_node(namespace, name),
        (Kind::Subscriptions, true) => graph.subscriber_names_and_types_by_node(namespace, name),
        (Kind::Servers, true) => graph.service_names_and_types_by_node(namespace, name),
        (Kind::Clients, true) => graph.client_names_and_types_by_node(namespace, name),
        // By kind without a node: not asked by rmw.
        (_, false) => NamesAndTypes::new(),
    })
}

/// How many publishers, subscriptions, servers or clients the topic or
/// service `full_name` has.
pub fn count(graph: &Graph, kind: Kind, full_name: &str) -> usize {
    match kind {
        Kind::Publishers => graph.publishers(full_name).len(),
        Kind::Subscriptions => graph.subscriptions(full_name).len(),
        Kind::Servers => graph.services(full_name).len(),
        Kind::Clients => graph.clients(full_name).len(),
        Kind::Topics | Kind::Services => 0,
    }
}

fn endpoint(e: &GraphEndpoint, type_name: &str) -> Endpoint {
    let (namespace, name) = match &e.node {
        Some((namespace, name)) => (namespace.as_str(), name.as_str()),
        None => (NODE_NAMESPACE_UNKNOWN, NODE_NAME_UNKNOWN),
    };
    Endpoint {
        node_name: c(name),
        node_namespace: c(namespace),
        type_name: c(type_name),
        hash: e.user_data().type_hash().map(|h| (h.version, h.value)),
        gid: e.gid,
        qos: e.qos,
    }
}

/// The clients (or the servers) of the ROS 2 service `service`: two
/// endpoints for each, its reader and then its writer, with the type of
/// the service (`pkg/srv/Name`) and, when they announce it, its hash.
///
/// A client is the writer of a request topic and the reader of the
/// reply topic of the same node of the same participant (a server the
/// other way); when a node has several of a service, they are paired
/// in the order of their GIDs. An endpoint without its other half (not
/// discovered yet) is left out.
pub fn service_endpoints(graph: &Graph, clients: bool, service: &str) -> Endpoints {
    let Ok((_, reply_topic)) = service_to_dds(service) else {
        return Endpoints::default();
    };
    let mut requests = if clients {
        graph.clients(service)
    } else {
        graph.services(service)
    };
    requests.sort_by_key(|e| e.gid);
    // The writers of the replies are the servers'.
    let mut replies = graph.dds_endpoints(&reply_topic, !clients);
    replies.sort_by_key(|e| e.gid);
    let mut out = Vec::new();
    for request in requests {
        let other = replies
            .iter()
            .position(|r| r.gid[..12] == request.gid[..12] && r.node == request.node);
        let Some(other) = other else {
            continue;
        };
        let reply = replies.remove(other);
        let type_name = request.ros_type();
        let (reader, writer) = if clients {
            (reply, request)
        } else {
            (request, reply)
        };
        for e in [reader, writer] {
            let mut e2 = endpoint(e, &type_name);
            // Not the hash of its request or response: that of the
            // service, when it says it.
            e2.hash = e
                .user_data()
                .get(SERVICE_TYPE_HASH_KEY)
                .and_then(TypeHash::parse)
                .map(|h| (h.version, h.value));
            out.push(e2);
        }
    }
    Endpoints(out)
}

/// The publishers (`writers`) or the subscriptions of a topic: of the
/// ROS 2 topic `topic` (`/chatter`), or with `no_mangle` of the DDS
/// topic of that name, with the types as DDS names them.
pub fn endpoints(graph: &Graph, writers: bool, topic: &str, no_mangle: bool) -> Endpoints {
    let found: Vec<&GraphEndpoint> = if no_mangle {
        graph.dds_endpoints(topic, writers)
    } else if writers {
        graph.publishers(topic)
    } else {
        graph.subscriptions(topic)
    };
    Endpoints(
        found
            .into_iter()
            .map(|e| {
                let type_name = if no_mangle {
                    e.dds_type.clone()
                } else {
                    e.ros_type()
                };
                endpoint(e, &type_name)
            })
            .collect(),
    )
}
